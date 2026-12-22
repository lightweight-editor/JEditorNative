#include "ui/WidgetHostClient.h"

#include "ui/HelperProcess.h"
#include "ui/McpBridge.h"

#include <QJsonDocument>
#include <QProcess>
#include <QTimer>

namespace je {

namespace {

constexpr int kStopTimeoutMs = 3000;
constexpr qsizetype kMaxLine = 16 * 1024 * 1024;

}  // namespace

WidgetHostClient::WidgetHostClient(QObject* parent, QString program) : QObject(parent), program_(std::move(program)) {}

WidgetHostClient::~WidgetHostClient() {
    stop();
}

QString WidgetHostClient::helperPath() {
    return McpBridge::helperPath(QStringLiteral("webview/JEditorWidgets.exe"));
}

bool WidgetHostClient::start() {
    if (process_) {
        return true;
    }
    const QString helper = program_.isEmpty() ? helperPath() : program_;
    if (helper.isEmpty()) {
        return false;
    }
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(helper);
    process->setProcessEnvironment(HelperProcess::environment());
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::readyReadStandardOutput, this, &WidgetHostClient::readOutput);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        if (process_ == process) {
            process_ = nullptr;
        }
        process->deleteLater();
        // 缺系統函式庫、系統不允許沙箱時一啟動就結束；不說的話按了按鈕什麼都不會發生
        // Without a system library, or where the system forbids the sandbox, it ends at once; unreported, the button
        // would seem to do nothing.
        if (status == QProcess::CrashExit || code != 0) {
            emit message(tr("The interactive view closed unexpectedly. Choose Open in Browser to see the widget."));
        }
    });
    // 沒能啟動時不會有 finished；不清掉的話之後每次顯示都寫進一個死掉的程序
    // A failed start emits no finished; without this, every later show would write into a dead process.
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) {
            return;
        }
        if (process_ == process) {
            process_ = nullptr;
        }
        process->deleteLater();
        emit message(tr("The interactive widget view is not installed."));
    });
    process->start();
    return true;
}

void WidgetHostClient::show(const QString& key, const QString& title, const QJsonObject& spec) {
    if (!start()) {
        emit message(tr("The interactive widget view is not installed."));
        return;
    }
    write({{"show", QJsonObject{{"key", key}, {"title", title}, {"spec", spec}}}});
}

void WidgetHostClient::forward(const QString& kind, const QJsonObject& content) {
    if (process_) {
        write({{"comm", QJsonObject{{"kind", kind}, {"content", content}, {"buffers", content.value("buffers").toArray()}}}});
    }
}

void WidgetHostClient::write(const QJsonObject& object) {
    if (process_) {
        process_->write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
    }
}

void WidgetHostClient::readOutput() {
    buffer_ += process_->readAllStandardOutput();
    if (buffer_.size() > kMaxLine) {
        buffer_.clear();
        stop();
        return;
    }
    qsizetype end = -1;
    while ((end = buffer_.indexOf('\n')) >= 0) {
        const QJsonObject line = QJsonDocument::fromJson(buffer_.left(end)).object();
        buffer_.remove(0, end + 1);
        if (line.value("send").isObject()) {
            const QJsonObject send = line.value("send").toObject();
            emit commSend(send.value("comm_id").toString(), send.value("data").toObject(), send.value("buffers").toArray());
        } else if (line.contains("ready")) {
            emit ready(line.value("ready").toString());
        } else if (line.contains("log")) {
            emit message(line.value("log").toString());
        }
    }
}

void WidgetHostClient::evaluateForTest(const QString& key, const QString& script) {
    write({{"eval", QJsonObject{{"key", key}, {"script", script}}}});
}

void WidgetHostClient::stop() {
    if (!process_) {
        return;
    }
    QProcess* process = std::exchange(process_, nullptr);
    process->disconnect(this);
    // 已結束的程序不會再發出 finished，直接釋放 / A process that already ended emits no further finished; release it now.
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    process->closeWriteChannel();
    QTimer::singleShot(kStopTimeoutMs, process, &QProcess::kill);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->setParent(nullptr);
}

}  // namespace je
