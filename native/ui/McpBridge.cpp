#include "ui/McpBridge.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QRandomGenerator>
#include <QTimer>

#include <array>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <QFile>

#include <dlfcn.h>
#endif

namespace je {

namespace {

constexpr int kTokenWords = 8;
constexpr int kStopTimeoutMs = 2000;
constexpr qsizetype kMaxLine = 1024 * 1024;

// 輔助程式和這個模組放在一起；用 python -m 啟動時，應用程式目錄是 Python 的
// The helper sits beside this module. Under python -m the application directory is Python's own.
QString moduleDirectory() {
#ifdef Q_OS_WIN
    HMODULE module = nullptr;
    const auto flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    std::array<wchar_t, MAX_PATH> path{};
    if (GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&moduleDirectory), &module)
        && GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size())) > 0) {
        return QFileInfo(QString::fromWCharArray(path.data())).absolutePath();
    }
#else
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(&moduleDirectory), &info) != 0 && info.dli_fname != nullptr) {
        return QFileInfo(QFile::decodeName(info.dli_fname)).absolutePath();
    }
#endif
    return QCoreApplication::applicationDirPath();
}

}  // namespace

McpBridge::McpBridge(Tool tool, QObject* parent) : QObject(parent), tool_(std::move(tool)) {}

McpBridge::~McpBridge() {
    stop();
}

QString McpBridge::helperPath(const QString& program) {
#ifdef Q_OS_WIN
    const QString& name = program;
#else
    // 呼叫端用 Windows 的檔名；其他平台的執行檔沒有 .exe / Callers give the Windows name; elsewhere there is no .exe.
    constexpr QLatin1StringView kWindowsSuffix(".exe");
    const QString name = program.endsWith(kWindowsSuffix) ? program.chopped(kWindowsSuffix.size()) : program;
#endif
    for (const QString& folder : {moduleDirectory(), QCoreApplication::applicationDirPath()}) {
        const QString path = folder + u'/' + name;
        if (QFileInfo(path).isExecutable()) {
            return path;
        }
    }
    return {};
}

void McpBridge::start(quint16 port) {
    stop();
    buffer_.clear();
    const QString helper = helperPath();
    if (helper.isEmpty()) {
        emit failed(tr("JEditorMcp.exe was not found next to the editor."));
        return;
    }
    std::array<quint32, kTokenWords> words{};
    QRandomGenerator::system()->fillRange(words.data(), words.size());
    token_ = QByteArray(reinterpret_cast<const char*>(words.data()), static_cast<qsizetype>(sizeof(words))).toHex();
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(helper);
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::readyReadStandardOutput, this, &McpBridge::readOutput);
    connect(process, &QProcess::finished, this, [this, process] {
        if (process_ == process) {
            process_ = nullptr;
            port_ = 0;
            emit stateChanged();
        }
        process->deleteLater();
    });
    process->start();
    process->write(QJsonDocument(QJsonObject{{"port", port}, {"token", QString::fromLatin1(token_)}}).toJson(QJsonDocument::Compact) + '\n');
}

void McpBridge::stop() {
    if (!process_) {
        return;
    }
    QProcess* process = std::exchange(process_, nullptr);
    process->disconnect(this);
    process->setParent(nullptr);
    if (process->state() == QProcess::NotRunning) {
        // 沒啟動成功的處理程序不會發 finished，直接回收 / One that never started emits no finished.
        process->deleteLater();
    } else {
        process->closeWriteChannel();
        QTimer::singleShot(kStopTimeoutMs, process, &QProcess::kill);
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
    }
    token_.clear();
    // 舊程序剩下的半行不能接到下一次啟動的輸出前面（超量時也不能讓下一次一開始就失敗）。
    // A partial line from the old process must not prefix the next start's output, nor make the next
    // start fail at once after an overflow.
    buffer_.clear();
    port_ = 0;
    emit stateChanged();
}

void McpBridge::readOutput() {
    buffer_ += process_->readAllStandardOutput();
    if (buffer_.size() > kMaxLine) {
        emit failed(tr("The MCP helper sent too much data and was stopped."));
        stop();
        return;
    }
    qsizetype end = -1;
    while (process_ && (end = buffer_.indexOf('\n')) >= 0) {
        const QByteArray line = buffer_.left(end);
        buffer_.remove(0, end + 1);
        handle(QJsonDocument::fromJson(line).object());
    }
}

void McpBridge::handle(const QJsonObject& message) {
    if (message.contains("listening")) {
        port_ = static_cast<quint16>(message.value("listening").toInt());
        emit stateChanged();
    } else if (message.contains("error")) {
        emit failed(tr("The MCP server could not listen on the chosen port. Another program may be using it."));
        stop();
    } else if (message.contains("call")) {
        const qint64 call = message.value("call").toInteger();
        tool_(message.value("tool").toString(), message.value("arguments").toObject(),
              [process = process_, call](const QJsonObject& result) {
                  if (process) {
                      process->write(QJsonDocument(QJsonObject{{"call", call}, {"result", result}}).toJson(QJsonDocument::Compact) + '\n');
                  }
              });
    }
}

QString McpBridge::clientConfiguration() const {
    if (!running()) {
        return {};
    }
    const QString url = QStringLiteral("http://127.0.0.1:%1/mcp").arg(port_);
    const QString header = QStringLiteral("Bearer ") + QString::fromLatin1(token_);
    const QJsonObject server{{"type", "http"}, {"url", url}, {"headers", QJsonObject{{"Authorization", header}}}};
    const QJsonObject config{{"mcpServers", QJsonObject{{"jeditor-native", server}}}};
    return QString::fromUtf8(QJsonDocument(config).toJson(QJsonDocument::Indented))
           + QStringLiteral("\nclaude mcp add --transport http jeditor-native %1 --header \"Authorization: %2\"\n").arg(url, header);
}

}  // namespace je
