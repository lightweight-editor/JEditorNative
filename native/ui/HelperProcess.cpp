#include "ui/HelperProcess.h"

#include <QJsonDocument>
#include <QProcess>
#include <QTimer>

namespace je {

namespace {

constexpr int kStopTimeoutMs = 3000;
constexpr qint64 kMaxLine = 1024 * 1024;
// 這段時間內異常結束算是啟動失敗；慢的機器載入 WebEngine 也要好幾秒
// Ending abnormally within this time counts as failing to start; a slow machine needs seconds just to load WebEngine.
constexpr qint64 kStartupMs = 30000;

}  // namespace

HelperProcess::HelperProcess(QString program, QObject* parent) : QObject(parent), program_(std::move(program)) {}

HelperProcess::~HelperProcess() {
    if (!process_) {
        return;
    }
    QProcess* process = std::exchange(process_, nullptr);
    process->disconnect(this);
    process->setParent(nullptr);
    if (process->state() == QProcess::NotRunning) {
        // 已經結束（或沒啟動）的不會再發 finished / A process that is not running emits no finished.
        process->deleteLater();
        return;
    }
    process->closeWriteChannel();
    QTimer::singleShot(kStopTimeoutMs, process, &QProcess::kill);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
}

bool HelperProcess::send(const QList<QJsonObject>& commands) {
    if (!process_ && !start()) {
        return false;
    }
    for (const QJsonObject& command : commands) {
        process_->write(QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n');
    }
    return true;
}

bool HelperProcess::running() const {
    return process_ != nullptr;
}

QProcessEnvironment HelperProcess::environment() {
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (const char* name : {"QT_QPA_PLATFORM", "QT_QPA_PLATFORM_PLUGIN_PATH", "QT_PLUGIN_PATH"}) {
        environment.remove(QString::fromLatin1(name));
    }
    return environment;
}

void HelperProcess::read() {
    while (process_ && process_->canReadLine()) {
        const QJsonDocument line = QJsonDocument::fromJson(process_->readLine());
        if (line.isObject()) {
            emit received(line.object());
        }
    }
    // 一直沒有換行就不是給我們的 / Without a line break for this long it is not meant for us.
    if (process_ && process_->bytesAvailable() > kMaxLine) {
        process_->readAll();
    }
}

bool HelperProcess::start() {
    if (program_.isEmpty()) {
        return false;
    }
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(program_);
    connect(process, &QProcess::readyReadStandardOutput, this, &HelperProcess::read);
    process->setStandardErrorFile(QProcess::nullDevice());
    process->setProcessEnvironment(environment());
    const auto discard = [this, process] {
        if (process_ == process) {
            process_ = nullptr;
        }
        process->deleteLater();
    };
    connect(process, &QProcess::finished, this, [this, discard](int code, QProcess::ExitStatus status) {
        discard();
        if ((status == QProcess::CrashExit || code != 0) && sinceStart_.elapsed() < kStartupMs) {
            emit failed();
        }
    });
    // 啟動失敗不會有 finished：不丟掉它的話之後每個指令都寫進一個死掉的處理程序。
    // A start failure emits no finished; without this every later command would go to a dead process.
    // Windows 在 start() 裡就回報，由 send() 回傳假；Unix 要等事件迴圈（計時已開始），改發 failed()
    // Windows reports it inside start(), so send() returns false; Unix reports it from the event loop, with the timer
    // already running, as failed().
    connect(process, &QProcess::errorOccurred, this, [this, discard](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) {
            return;
        }
        discard();
        if (sinceStart_.isValid()) {
            emit failed();
        }
    });
    sinceStart_.invalidate();
    process->start();
    sinceStart_.start();
    // 失敗時 errorOccurred 已在 start() 裡同步發出並清掉 process_ / On failure errorOccurred already fired inside
    // start() and cleared process_.
    return process_ != nullptr;
}

}  // namespace je
