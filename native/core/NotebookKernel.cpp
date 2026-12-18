#include "core/NotebookKernel.h"

#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace je {

namespace {

constexpr int kShutdownTimeoutMs = 5000;
constexpr qsizetype kMaxPacketBytes = 3 * 1024 * 1024;
constexpr qsizetype kInlineBytes = 8192;

// 獨立的控制通道監看 EOF，執行中的儲存格也能停止。
// The reader watches for EOF even during a long cell, allowing cancellation without blocking the GUI.
const char kKernelBridge[] = R"py(import base64
import json
import os
import queue
import subprocess
import sys
import threading

MAX_BYTES = 2 * 1024 * 1024
MAX_OUTPUTS = 256
MAX_INPUT = 64 * 1024
COMM_KINDS = {"comm_open", "comm_msg", "comm_close"}
shutdown = threading.Event()
inbox = queue.Queue()


def respond(payload):
    packet = json.dumps(payload, ensure_ascii=False, default=str, allow_nan=False)
    sys.stdout.buffer.write(packet.encode("utf-8", "replace") + b"\n")
    sys.stdout.buffer.flush()


def listen():
    packet = bytearray()
    try:
        while data := os.read(0, 16384):
            packet.extend(data)
            while b"\n" in packet:
                end = packet.index(b"\n")
                inbox.put(json.loads(packet[:end]))
                del packet[:end + 1]
    finally:
        shutdown.set()


def forward_comm(kind, content, buffers=None):
    # Interactive widgets: hand the comm message to the editor, which draws native controls.
    packet = {"kind": kind, "content": {key: content.get(key) for key in ("comm_id", "target_name", "data")}}
    # Binary buffers (array data of plotting widgets) travel as base64.
    packet["content"]["buffers"] = [base64.b64encode(bytes(buffer)).decode("ascii") for buffer in buffers or []]
    if len(json.dumps(packet, default=str)) <= MAX_BYTES:
        respond({"comm": packet})


def send_comm(client, request):
    content = {"comm_id": str(request.get("comm_id", "")), "data": request.get("data", {})}
    buffers = [base64.b64decode(item) for item in request.get("buffers", [])[:64]]
    client.session.send(client.shell_channel.socket, "comm_msg", content, buffers=buffers)


def drain_comms(client):
    # Widget callbacks run after the cell finished; their updates arrive while the kernel is idle.
    while True:
        try:
            msg = client.get_iopub_msg(timeout=0)
        except queue.Empty:
            return
        if msg["msg_type"] in COMM_KINDS:
            forward_comm(msg["msg_type"], msg["content"], msg.get("buffers"))


def run_silent(manager, client, source):
    # Helper code from the editor (for example exporting a widget): no history, no outputs, no stdin.
    msg_id = client.execute(source, silent=True, store_history=False, allow_stdin=False)
    reply = read_reply(manager, client.get_shell_msg, msg_id)
    content = reply["content"] if reply else {}
    respond({"silent": {"ok": content.get("status") == "ok", "error": str(content.get("evalue", ""))[:1000]}})


def output_record(kind, content):
    if kind == "stream":
        return {"output_type": kind, "name": content["name"], "text": content["text"]}
    if kind == "error":
        return {"output_type": kind, **{key: content[key] for key in ("ename", "evalue", "traceback")}}
    if kind in {"display_data", "execute_result", "update_display_data"}:
        record = {"output_type": "display_data", "data": content["data"], "metadata": content["metadata"]}
        if kind == "execute_result":
            record.update(output_type=kind, execution_count=content["execution_count"])
        return record
    return None


def answer_input(client, msg_id):
    # input() in a cell: forward the prompt and wait for the editor's reply.
    try:
        msg = client.get_stdin_msg(timeout=0)
    except queue.Empty:
        return
    if msg["msg_type"] != "input_request" or msg["parent_header"].get("msg_id") != msg_id:
        return
    content = msg["content"]
    respond({"input": {"prompt": str(content.get("prompt", ""))[:1000], "password": bool(content.get("password"))}})
    while not shutdown.is_set():
        try:
            request = inbox.get(timeout=0.2)
        except queue.Empty:
            continue
        if "input" in request:
            client.input(str(request["input"])[:MAX_INPUT])
            return


def read_reply(manager, channel, msg_id, idle=None):
    while not shutdown.is_set():
        try:
            msg = channel(timeout=0.2)
        except queue.Empty:
            if not manager.is_alive():
                raise RuntimeError("Jupyter kernel exited")
            if idle:
                idle()
            continue
        if msg["parent_header"].get("msg_id") == msg_id:
            return msg
    return None


def execute(manager, client, source):
    msg_id = client.execute(source, allow_stdin=True, stop_on_error=True)
    outputs, displays, size = [], {}, 0
    clear_pending, truncated = False, False
    while msg := read_reply(manager, client.get_iopub_msg, msg_id, lambda: answer_input(client, msg_id)):
        kind, content = msg["msg_type"], msg["content"]
        if kind == "status" and content.get("execution_state") == "idle":
            break
        if kind in COMM_KINDS:
            forward_comm(kind, content, msg.get("buffers"))
            continue
        record = output_record(kind, content)
        if kind == "clear_output" and content.get("wait"):
            clear_pending = True
            continue
        if kind == "clear_output" or (clear_pending and record):
            outputs, displays, size = [], {}, 0
            clear_pending, truncated = False, False
        if not record or truncated:
            continue
        size += len(json.dumps(record, ensure_ascii=False, default=str).encode("utf-8", "replace"))
        if len(outputs) >= MAX_OUTPUTS or size > MAX_BYTES:
            truncated = True
            outputs.append({"output_type": "stream", "name": "stderr", "text": "[Output limit reached]\n"})
            continue
        display_id = content.get("transient", {}).get("display_id")
        if kind == "update_display_data" and display_id in displays:
            outputs[displays[display_id]] = record
        else:
            if display_id:
                displays[display_id] = len(outputs)
            outputs.append(record)
    reply = read_reply(manager, client.get_shell_msg, msg_id)
    if reply:
        content = reply["content"]
        respond({"outputs": outputs, "count": content.get("execution_count"), "ok": content.get("status") == "ok"})


def run():
    from jupyter_client import KernelManager
    import ipykernel

    threading.Thread(target=listen, daemon=True).start()
    manager = KernelManager(kernel_name="python3")
    # 使用選取的直譯器，不接受筆記本內的啟動命令。
    # Never take executable arguments from the notebook.
    manager.kernel_spec.argv = [sys.executable, "-m", "ipykernel_launcher", "-f", "{connection_file}"]
    options = {"creationflags": subprocess.CREATE_NO_WINDOW} if os.name == "nt" else {}
    manager.start_kernel(stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **options)
    client = manager.blocking_client()
    try:
        client.start_channels()
        client.wait_for_ready(timeout=30)
        while not shutdown.is_set():
            try:
                request = inbox.get(timeout=0.2)
            except queue.Empty:
                if not manager.is_alive():
                    raise RuntimeError("Jupyter kernel exited")
                drain_comms(client)
                continue
            if "comm" in request:
                send_comm(client, request["comm"])
                drain_comms(client)
            elif "silent" in request:
                run_silent(manager, client, request["silent"])
            elif "source" in request:
                execute(manager, client, request["source"])
    finally:
        client.stop_channels()
        manager.shutdown_kernel(now=True)


try:
    run()
except Exception as exc:
    respond({"error": str(exc)[:1000]})
)py";

QJsonObject decode(const QByteArray& data) {
    return QJsonDocument::fromJson(data).object();
}

}  // namespace

NotebookKernel::NotebookKernel(QObject* parent) : QObject(parent) {}

NotebookKernel::~NotebookKernel() {
    stop();
}

bool NotebookKernel::execute(const QString& interpreter, const QString& folder, const QString& source) {
    if (busy_ || interpreter.isEmpty()) {
        return false;
    }
    busy_ = true;
    if (process_ == nullptr) {
        start(interpreter, folder);
    }
    const auto data = QJsonDocument(QJsonObject{{"source", source}}).toJson(QJsonDocument::Compact) + '\n';
    if (!process_ || process_->write(data) != data.size()) {
        stop();
        return false;
    }
    return true;
}

void NotebookKernel::start(const QString& interpreter, const QString& folder) {
    process_ = new QProcess(this);
    process_->setWorkingDirectory(folder);
    process_->setStandardErrorFile(QProcess::nullDevice());
#ifdef Q_OS_WIN
    process_->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_NO_WINDOW; });
#endif
    connect(process_, &QProcess::readyReadStandardOutput, this, &NotebookKernel::readOutput);
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            fail(tr("Cannot start Python. Check the selected interpreter."));
        }
    });
    connect(process_, &QProcess::finished, this, [this] {
        fail(tr("Jupyter kernel exited. Check the interpreter and run the cell again."));
    });
    process_->start(interpreter, {"-u", "-c", QString::fromUtf8(kKernelBridge)});
}

void NotebookKernel::stop() {
    busy_ = false;
    decoding_ = false;
    silentBusy_ = false;
    buffer_.clear();
    if (!process_) {
        return;
    }
    auto* process = process_;
    process_ = nullptr;
    process->disconnect(this);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    // 關閉視窗時讓橋接程式自行關閉核心，避免 QProcess 解構時阻塞介面。
    // The bridge owns kernel shutdown. Let it finish asynchronously even when its window closes.
    process->setParent(nullptr);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::finished, this, &NotebookKernel::shutdownFinished);
    connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
        }
    });
    process->closeWriteChannel();
    QTimer::singleShot(kShutdownTimeoutMs, process, &QProcess::kill);
}

void NotebookKernel::readOutput() {
    buffer_ += process_->readAllStandardOutput();
    drainLines();
}

// 一行一個封包（元件的 comm 訊息常常一次來好幾行）。大的封包在工作執行緒解析，解析時後面的行先等著，維持順序。
// One packet per line; widget comm messages often arrive several at once. A large packet is parsed on a worker and
// the lines after it wait, keeping the order.
void NotebookKernel::drainLines() {
    qsizetype end = -1;
    while (process_ && !decoding_ && (end = buffer_.indexOf('\n')) >= 0) {
        QByteArray line = buffer_.left(end + 1);
        buffer_.remove(0, end + 1);
        replyBytes_ = static_cast<int>(line.size());
        if (line.size() <= kInlineBytes) {
            accept(decode(line));
            continue;
        }
        decoding_ = true;
        auto* watcher = new QFutureWatcher<QJsonObject>(this);
        connect(watcher, &QFutureWatcher<QJsonObject>::finished, this, [this, watcher, owner = QPointer<QProcess>(process_)] {
            watcher->deleteLater();
            decoding_ = false;
            if (owner && owner == process_) {
                accept(watcher->result());
                drainLines();
            }
        });
        watcher->setFuture(QtConcurrent::run(decode, std::move(line)));
    }
    if (process_ && buffer_.size() > kMaxPacketBytes) {
        fail(tr("The kernel response exceeded the output limit."));
    }
}

bool NotebookKernel::runSilently(const QString& source) {
    if (!process_ || busy_ || silentBusy_) {
        return false;
    }
    const auto line = QJsonDocument(QJsonObject{{"silent", source}}).toJson(QJsonDocument::Compact) + '\n';
    silentBusy_ = process_->write(line) == line.size();
    return silentBusy_;
}

bool NotebookKernel::sendComm(const QString& commId, const QJsonObject& data, const QJsonArray& buffers) {
    if (!process_) {
        return false;
    }
    const QJsonObject comm{{"comm_id", commId}, {"data", data}, {"buffers", buffers}};
    const auto line = QJsonDocument(QJsonObject{{"comm", comm}}).toJson(QJsonDocument::Compact) + '\n';
    return process_->write(line) == line.size();
}

bool NotebookKernel::provideInput(const QString& text) {
    if (!process_ || !busy_) {
        return false;
    }
    const auto data = QJsonDocument(QJsonObject{{"input", text}}).toJson(QJsonDocument::Compact) + '\n';
    return process_->write(data) == data.size();
}

void NotebookKernel::accept(const QJsonObject& packet) {
    if (packet.value("silent").isObject()) {
        silentBusy_ = false;
        const QJsonObject result = packet.value("silent").toObject();
        emit silentFinished(result.value("ok").toBool(), result.value("error").toString());
        return;
    }
    if (packet.value("comm").isObject()) {
        const QJsonObject comm = packet.value("comm").toObject();
        emit commReceived(comm.value("kind").toString(), comm.value("content").toObject());
        return;
    }
    if (busy_ && packet.value("input").isObject()) {
        const QJsonObject request = packet.value("input").toObject();
        emit inputRequested(request.value("prompt").toString(), request.value("password").toBool());
        return;
    }
    if (packet.contains("error")) {
        fail(tr("Jupyter needs jupyter_client and ipykernel in the selected interpreter. %1").arg(packet.value("error").toString()));
    } else if (!busy_ || !packet.value("outputs").isArray() || !packet.value("ok").isBool()) {
        fail(tr("Invalid Jupyter response."));
    } else {
        busy_ = false;
        emit completed(packet.value("outputs").toArray(), packet.value("count"), packet.value("ok").toBool());
    }
}

void NotebookKernel::fail(const QString& message) {
    stop();
    emit failed(message);
}

}  // namespace je
