#include "core/ConsoleProcess.h"

#include "core/ProcessTree.h"

#include <QApplicationStatic>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QMutex>
#include <QProcess>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QTimer>

#include <algorithm>
#include <optional>
#include <utility>

namespace je {

namespace {

constexpr qsizetype kBacklogCharacters = 256 * 1024;
constexpr qsizetype kBacklogSpans = 2048;
constexpr qsizetype kSpanCharacters = 4096;
constexpr int kSpanLines = 128;
constexpr qsizetype kFrameCharacters = 8192;
constexpr int kFrameSpans = 64;
constexpr int kFrameLines = 256;
constexpr int kFrameIntervalMs = 4;

struct Exit {
    int code;
    bool crashed;
    QString launchError;
};

class ConsoleThread final : public QThread {
public:
    ConsoleThread() {
        setObjectName(QStringLiteral("Console I/O"));
        start();
    }

    ~ConsoleThread() override {
        // 整個程式結束時才回收執行緒，關閉或重跑分頁均不等待。
        // Only join at application teardown. Tab closure and reruns never wait.
        quit();
        wait();
    }
};

Q_APPLICATION_STATIC(ConsoleThread, consoleThread)

}  // namespace

struct ConsoleQueue {
    QMutex lock;
    QList<ConsoleSpan> pending;
    qsizetype characters = 0;
    bool dropped = false;
    bool scheduled = false;
    std::optional<Exit> exit;
    qint64 elapsed = -1;
};

namespace {

class ConsoleWorker final : public QObject {
    Q_OBJECT

public:
    ConsoleWorker(std::shared_ptr<ConsoleQueue> queue, ConsoleDirectory directory)
        : queue_(std::move(queue)), directory_(std::move(directory)), process_(new QProcess(this)) {}

    void launch(const RunCommand& command) {
        QProcessEnvironment environment = command.environment;
        environment.insert("PYTHONUNBUFFERED", "1");
        environment.insert("PYTHONIOENCODING", "utf-8");
        process_->setProcessEnvironment(environment);
        process_->setWorkingDirectory(command.workingDirectory);
        process_->setProgram(command.program);
#ifdef Q_OS_WIN
        if (!command.nativeArguments.isEmpty()) {
            process_->setNativeArguments(command.nativeArguments);
        } else
#endif
        {
            process_->setArguments(command.arguments);
        }
        connect(process_, &QProcess::readyReadStandardOutput, this, [this] { read(false); });
        connect(process_, &QProcess::readyReadStandardError, this, [this] { read(true); });
        connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                finish({-1, true, process_->errorString()});
            }
        });
        connect(process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            const auto elapsed = clock_.nsecsElapsed();
            read(false);
            read(true);
            finish({code, status == QProcess::CrashExit, {}}, elapsed);
        });
        connect(process_, &QProcess::started, this, [this] {
            tree_.attach(*process_);
            if (stopped_) {
                tree_.kill(*process_);
            }
        });
        ProcessTree::prepare(*process_);
        clock_.start();
        process_->start();
    }

    void write(const QByteArray& bytes) {
        if (process_->state() != QProcess::NotRunning) {
            process_->write(bytes);
        }
    }

    void stop() {
        stopped_ = true;
        if (process_->state() != QProcess::NotRunning) {
            tree_.kill(*process_);
        }
    }

    void shutdown() {
        process_->disconnect(this);
        if (process_->state() != QProcess::NotRunning) {
            tree_.kill(*process_);
            process_->waitForFinished(500);
        }
        deleteLater();
    }

signals:
    void ready();

private:
    void finish(Exit exit, qint64 elapsed = -1) {
        QMutexLocker lock(&queue_->lock);
        queue_->elapsed = elapsed;
        queue_->exit = std::move(exit);
        schedule();
        deleteLater();
    }

    void schedule() {
        if (!queue_->scheduled) {
            queue_->scheduled = true;
            emit ready();
        }
    }

    void enqueue(ConsoleSpan span) {
        QMutexLocker lock(&queue_->lock);
        // 顯示追不上子程序時只保留尾端，不能讓 Qt 事件佇列跟著輸出量無限增加。
        // Keep the tail if rendering falls behind. At most one wake-up sits in the Qt event queue.
        while (queue_->characters + span.text.size() > kBacklogCharacters || queue_->pending.size() >= kBacklogSpans) {
            queue_->characters -= queue_->pending.takeFirst().text.size();
            queue_->dropped = true;
        }
        queue_->characters += span.text.size();
        queue_->pending.append(std::move(span));
        schedule();
    }

    void read(bool error) {
        auto& stream = error ? stderr_ : stdout_;
        const QByteArray bytes = error ? process_->readAllStandardError() : process_->readAllStandardOutput();
        for (qsizetype at = 0; at < bytes.size(); at += kSpanCharacters) {
            const QString text = stream.decoder.decode(QByteArrayView(bytes).sliced(
                at, std::min(kSpanCharacters, bytes.size() - at)));
            for (const auto& span : stream.ansi.feed(text)) {
                split(span, error);
            }
        }
    }

    void split(const AnsiSpan& span, bool error) {
        const auto& text = span.text;
        qsizetype start = 0;
        while (start < text.size()) {
            if (text.at(start) == u'\r') {
                carriageReturn_ = true;
                ++start;
                continue;
            }
            const bool replace = std::exchange(carriageReturn_, false) && text.at(start) != u'\n';
            qsizetype end = start;
            int lines = 0;
            while (end < text.size() && end - start < kSpanCharacters && text.at(end) != u'\r') {
                if (text.at(end++) == u'\n' && ++lines == kSpanLines) {
                    break;
                }
            }
            if (end < text.size() && text.at(end).isLowSurrogate() && text.at(end - 1).isHighSurrogate()) {
                --end;
            }
            enqueue({text.mid(start, end - start), span.style, error, replace});
            start = end;
        }
    }

    struct Stream {
        QStringDecoder decoder{QStringDecoder::Utf8};
        AnsiParser ansi;
    };

    std::shared_ptr<ConsoleQueue> queue_;
    ConsoleDirectory directory_;
    QProcess* process_;
    ProcessTree tree_;
    QElapsedTimer clock_;
    Stream stdout_;
    Stream stderr_;
    bool carriageReturn_ = false;
    bool stopped_ = false;
};

}  // namespace

QFuture<ConsoleDirectory> createConsoleDirectory(const QString& prefix) {
    return QtConcurrent::run([prefix] {
        const QString pattern = QDir::tempPath() + QStringLiteral("/jeditor-") + prefix + QStringLiteral("-XXXXXX");
        return ConsoleDirectory(new QTemporaryDir(pattern), [](QTemporaryDir* dir) {
            if (QCoreApplication::closingDown()) {
                delete dir;
            } else {
                QThreadPool::globalInstance()->start([dir] { delete dir; });
            }
        });
    });
}

ConsoleProcess::ConsoleProcess(const RunCommand& command, QObject* parent, ConsoleDirectory directory)
    : QObject(parent), queue_(std::make_shared<ConsoleQueue>()) {
    auto* worker = new ConsoleWorker(queue_, std::move(directory));
    auto* io = consoleThread();
    worker->moveToThread(io);
    connect(io, &QThread::finished, worker, &ConsoleWorker::shutdown);
    connect(this, &QObject::destroyed, worker, &ConsoleWorker::stop);
    connect(this, &ConsoleProcess::stop, worker, &ConsoleWorker::stop);
    connect(this, &ConsoleProcess::writeInput, worker, &ConsoleWorker::write);
    connect(worker, &ConsoleWorker::ready, this, &ConsoleProcess::drain, Qt::QueuedConnection);
    QMetaObject::invokeMethod(worker, [worker, command] { worker->launch(command); }, Qt::QueuedConnection);
}

qint64 ConsoleProcess::elapsedNanoseconds() const {
    QMutexLocker lock(&queue_->lock);
    return queue_->elapsed;
}

void ConsoleProcess::clearOutput() {
    QMutexLocker lock(&queue_->lock);
    queue_->pending.clear();
    queue_->characters = 0;
    queue_->dropped = false;
}

void ConsoleProcess::drain() {
    QList<ConsoleSpan> spans;
    std::optional<Exit> exit;
    bool dropped = false;
    {
        QMutexLocker lock(&queue_->lock);
        dropped = std::exchange(queue_->dropped, false);
        qsizetype characters = 0;
        qsizetype lines = 0;
        while (!queue_->pending.isEmpty() && characters < kFrameCharacters && lines < kFrameLines
               && spans.size() < kFrameSpans) {
            spans.append(queue_->pending.takeFirst());
            characters += spans.last().text.size();
            lines += spans.last().text.count(u'\n');
        }
        queue_->characters -= characters;
        if (queue_->pending.isEmpty()) {
            queue_->scheduled = false;
            exit = queue_->exit;
        } else {
            QTimer::singleShot(kFrameIntervalMs, this, &ConsoleProcess::drain);
        }
    }
    if (!spans.isEmpty() || dropped) {
        emit received(spans, dropped);
    }
    if (exit) {
        emit finished(exit->code, exit->crashed, exit->launchError);
    }
}

}  // namespace je

#include "ConsoleProcess.moc"
