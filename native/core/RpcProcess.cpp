#include "core/RpcProcess.h"

#include "core/DapInbox.h"
#include "core/JsonRpcFraming.h"
#include "core/PluginCommands.h"

#include <QApplicationStatic>
#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include <utility>

namespace je {

namespace {

constexpr int kCloseTimeoutMs = 500;
constexpr int kOutputIntervalMs = 4;
constexpr qsizetype kErrorOutputLimit = 16 * 1024;

// 多個伺服器共用一個事件迴圈，不為閒置的伺服器各留一條執行緒。
// All servers share one event loop so idle servers do not each tie up a thread.
class RpcThread final : public QThread {
public:
    RpcThread() {
        setObjectName(QStringLiteral("RPC I/O"));
        start();
    }

    ~RpcThread() override {
        // 僅在應用程式銷毀時回收執行緒，關閉專案或重新啟動伺服器都不等待。
        // Join only at application destruction, never on project close or server restart.
        quit();
        wait();
    }
};

Q_APPLICATION_STATIC(RpcThread, rpcThread)

class RpcWorker final : public QObject {
    Q_OBJECT

public:
    explicit RpcWorker(std::shared_ptr<DapInbox> inbox) : inbox_(std::move(inbox)) {}

    void launch(const RpcProcess::Launch& launch) {
        process_.setWorkingDirectory(launch.directory);
        process_.setProcessEnvironment(launch.environment);
        if (launch.peer == RpcProcess::Peer::DebugAdapter) {
            const auto& program = launch.command.first();
            const auto resolved = QFileInfo(program).isAbsolute() ? program : QStandardPaths::findExecutable(program);
            if (resolved.isEmpty()) {
                failStart(QStringLiteral("Could not find %1 on PATH").arg(program));
                return;
            }
            process_.setProgram(resolved);
            process_.setArguments(launch.command.mid(1));
            connect(&process_, &QProcess::readyReadStandardError, this, &RpcWorker::readErrors);
        } else {
            const LaunchPlan plan = planLaunch(launch.command.first(), launch.command.mid(1), [](const QString& path) {
                return QFileInfo(path).isFile();
            });
            if (!plan.error.isEmpty()) {
                failStart(plan.error);
                return;
            }
            process_.setProgram(plan.program);
            process_.setArguments(plan.arguments);
#ifdef Q_OS_WIN
            process_.setNativeArguments(plan.nativeArguments);
#endif
            process_.setStandardErrorFile(QProcess::nullDevice());
        }
        connect(&process_, &QProcess::started, this, &RpcWorker::onStarted);
        connect(&process_, &QProcess::readyReadStandardOutput, this, &RpcWorker::readOutput);
        connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            // 子程序可能在寫出最後一則訊息後立刻退出，先送完再通知用戶端。
            // A peer may exit immediately after its final write. Deliver that message before the exit.
            readOutput();
            readErrors();
            finish(code, status == QProcess::CrashExit, QString::fromUtf8(errors_));
        });
        connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                failStart(QStringLiteral("Could not start %1: %2").arg(process_.program(), process_.errorString()));
            } else if (error == QProcess::ReadError || error == QProcess::WriteError) {
                // 管道損壞後無法配對回應，結束程序才能釋放等候中的請求。
                // A broken pipe can leave requests waiting forever even when the peer stays alive.
                emit logMessage(QStringLiteral("%1: %2").arg(process_.program(), process_.errorString()));
                process_.kill();
            }
        });
        process_.start();
        if (!launch.input.isEmpty()) {
            process_.write(launch.input);
        }
    }

    void write(const QJsonObject& message) {
        if (process_.state() == QProcess::Starting) {
            startup_.append(message);
        } else if (process_.state() == QProcess::Running) {
            process_.write(MessageFramer::encode(message));
        }
    }

    void killAfter(int timeoutMs) {
        if (timeoutMs > 0) {
            QTimer::singleShot(timeoutMs, this, [this] { killAfter(0); });
            return;
        }
        killRequested_ = true;
        process_.kill();
    }

    void release() {
        released_ = true;
        if (process_.state() == QProcess::Running) {
            process_.closeWriteChannel();
        }
        killAfter(kCloseTimeoutMs);
    }

    void finishThread() {
        // 事件迴圈已經停止，計時器不會再觸發。僅在背景執行緒收尾時等候子程序。
        // Timers cannot fire after this loop stops. Reap any remaining child on the I/O thread.
        if (process_.state() != QProcess::NotRunning) {
            process_.disconnect(this);
            if (inbox_) {
                // 偵錯轉接器收到 EOF 後會結束自己啟動的程式。
                // Let a debug adapter terminate its own launched program on EOF.
                process_.closeWriteChannel();
                process_.waitForFinished(kCloseTimeoutMs);
            }
            if (process_.state() != QProcess::NotRunning) {
                process_.kill();
                process_.waitForFinished(kCloseTimeoutMs);
            }
        }
        deleteLater();
    }

signals:
    void message(const QJsonObject& message);
    void adapterReady();
    void logMessage(const QString& text);
    void exited(int exitCode, bool crashed, const QString& errorOutput);

private:
    void failStart(const QString& text) {
        // 啟動失敗時 Qt 不會送出 finished / Qt omits finished on startup failure.
        emit logMessage(text);
        finish(-1, true, text);
    }

    void finish(int code, bool crashed, const QString& errors) {
        if (!inbox_) {
            emit exited(code, crashed, errors);
        } else if (inbox_->finish({code, crashed, errors})) {
            emit adapterReady();
        }
        deleteLater();
    }

    void onStarted() {
        if (killRequested_) {
            process_.kill();
            return;
        }
        for (const QJsonObject& message : std::exchange(startup_, {})) {
            write(message);
        }
        if (released_) {
            process_.closeWriteChannel();
        }
    }

    void readOutput() {
        framer_.append(process_.readAllStandardOutput());
        while (const auto frame = framer_.nextMessage()) {
            if (!frame->error.isEmpty()) {
                emit logMessage(QStringLiteral("Unreadable message from %1: %2").arg(process_.program(), frame->error));
            } else if (!inbox_) {
                emit message(frame->object);
            } else if (inbox_->append(frame->object)) {
                emit adapterReady();
            }
        }
    }

    void readErrors() {
        errors_.append(process_.readAllStandardError());
        errors_ = errors_.right(kErrorOutputLimit);
    }

    QProcess process_{this};
    std::shared_ptr<DapInbox> inbox_;
    MessageFramer framer_;
    QList<QJsonObject> startup_;
    QByteArray errors_;
    bool released_ = false;
    bool killRequested_ = false;
};

}  // namespace

RpcProcess::RpcProcess(Launch launch, QObject* parent) : QObject(parent) {
    if (launch.peer == Peer::DebugAdapter) {
        inbox_ = std::make_shared<DapInbox>();
    }
    auto* worker = new RpcWorker(inbox_);
    worker->moveToThread(rpcThread());
    connect(rpcThread(), &QThread::finished, worker, &RpcWorker::finishThread);
    connect(this, &RpcProcess::write, worker, &RpcWorker::write, Qt::QueuedConnection);
    connect(this, &RpcProcess::killAfter, worker, &RpcWorker::killAfter, Qt::QueuedConnection);
    connect(this, &RpcProcess::released, worker, &RpcWorker::release, Qt::QueuedConnection);
    connect(worker, &RpcWorker::message, this, &RpcProcess::message, Qt::QueuedConnection);
    connect(worker, &RpcWorker::adapterReady, this, &RpcProcess::drainAdapter, Qt::QueuedConnection);
    connect(worker, &RpcWorker::logMessage, this, &RpcProcess::logMessage, Qt::QueuedConnection);
    connect(worker, &RpcWorker::exited, this, &RpcProcess::finish, Qt::QueuedConnection);
    QMetaObject::invokeMethod(worker, [worker, launch = std::move(launch)] { worker->launch(launch); }, Qt::QueuedConnection);
}

void RpcProcess::drainAdapter() {
    const QPointer<RpcProcess> guard(this);
    auto batch = inbox_->take();
    if (batch.omitted) {
        const QJsonObject body{{"category", "stderr"}, {"output", tr("\n… output skipped while catching up …\n")}};
        batch.messages.prepend({{"type", "event"}, {"event", "output"}, {"body", body}});
    }
    for (const auto& packet : std::as_const(batch.messages)) {
        emit message(packet);
        if (!guard) {
            return;
        }
    }
    if (batch.more) {
        QTimer::singleShot(kOutputIntervalMs, this, &RpcProcess::drainAdapter);
    } else if (batch.exit) {
        finish(batch.exit->code, batch.exit->crashed, batch.exit->errors);
    }
}

void RpcProcess::finish(int exitCode, bool crashed, const QString& errors) {
    running_ = false;
    emit exited(exitCode, crashed, errors);
}

RpcProcess::~RpcProcess() {
    emit released();
}

}  // namespace je

#include "RpcProcess.moc"
