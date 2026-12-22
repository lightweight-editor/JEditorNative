#include "ui/HelperProcess.h"

#include <QJsonDocument>
#include <QProcess>
#include <QTimer>

namespace je {

namespace {

constexpr int kStopTimeoutMs = 3000;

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

bool HelperProcess::start() {
    if (program_.isEmpty()) {
        return false;
    }
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(program_);
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    // 輔助程式開自己的視窗，要真正的平台外掛，不沿用編輯器或測試的設定
    // The helper opens its own window and needs the real platform plugin, not the editor's or a test's setting.
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.remove(QStringLiteral("QT_QPA_PLATFORM"));
    process->setProcessEnvironment(environment);
    const auto discard = [this, process] {
        if (process_ == process) {
            process_ = nullptr;
        }
        process->deleteLater();
    };
    connect(process, &QProcess::finished, this, discard);
    // 啟動失敗不會有 finished：不丟掉它的話之後每個指令都寫進一個死掉的處理程序。
    // A start failure emits no finished; without this every later command would go to a dead process.
    connect(process, &QProcess::errorOccurred, this, [discard](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            discard();
        }
    });
    process->start();
    // 失敗時 errorOccurred 已在 start() 裡同步發出並清掉 process_ / On failure errorOccurred already fired inside
    // start() and cleared process_.
    return process_ != nullptr;
}

}  // namespace je
