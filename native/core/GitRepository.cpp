#include "core/GitRepository.h"

#include "core/Settings.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>

#include <memory>

namespace je {

namespace {

constexpr int kStopWaitMs = 1000;

int laneIndex(GitRepository::Lane lane) {
    return lane == GitRepository::Lane::Read ? 0 : 1;
}

QProcessEnvironment gitEnvironment(GitRepository::Lane lane) {
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // 缺少帳密時直接失敗，不要在看不見的終端機上等輸入
    // Fail when a credential is missing instead of waiting for input on a terminal nobody sees.
    environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    // 「繼續變基」等命令不要開編輯器等人存檔，直接用現成的訊息
    // Commands such as rebase --continue must not open an editor and wait; the prepared message is used.
    environment.insert(QStringLiteral("GIT_EDITOR"), QStringLiteral("true"));
    if (lane == GitRepository::Lane::Read) {
        // 查狀態時不搶索引鎖，使用者同時在終端機下的 git 指令才不會失敗
        // Status reads take no index lock, so a git command the user runs meanwhile does not fail.
        environment.insert(QStringLiteral("GIT_OPTIONAL_LOCKS"), QStringLiteral("0"));
    }
    return environment;
}

}  // namespace

GitRepository::GitRepository(QObject* parent) : QObject(parent), refreshTimer_(new QTimer(this)) {
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(kRefreshDelayMs);
    connect(refreshTimer_, &QTimer::timeout, this, &GitRepository::refreshNow);
}

GitRepository::~GitRepository() {
    for (QProcess*& process : running_) {
        if (process != nullptr) {
            process->disconnect(this);
            process->kill();
            process->waitForFinished(kStopWaitMs);
        }
    }
}

void GitRepository::setProjectRoot(const QString& root) {
    ++generation_;
    queues_[0].clear();
    queues_[1].clear();
    root_.clear();
    gitDir_.clear();
    status_ = {};
    operation_ = GitOperation::None;
    emit rootChanged();
    emit statusChanged();
    if (root.isEmpty()) {
        return;
    }
    const int generation = generation_;
    Job job;
    job.arguments = {QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel"), QStringLiteral("--absolute-git-dir")};
    job.workingDirectory = root;
    job.handler = [this, generation](bool ok, const QByteArray& output, const QString&) {
        const QStringList lines = QString::fromUtf8(output).split(u'\n', Qt::SkipEmptyParts);
        if (!ok || generation != generation_ || lines.size() < 2) {
            return;
        }
        root_ = QDir::cleanPath(lines[0].trimmed());
        gitDir_ = QDir::cleanPath(lines[1].trimmed());
        emit rootChanged();
        refreshNow();
    };
    enqueue(std::move(job), Lane::Read);
}

QString GitRepository::relativePath(const QString& absolutePath) const {
    if (root_.isEmpty() || absolutePath.isEmpty()) {
        return {};
    }
    const QString relative = QDir(root_).relativeFilePath(absolutePath);
    if (relative.startsWith(QStringLiteral("../")) || relative == QStringLiteral("..") || QDir::isAbsolutePath(relative)) {
        return {};
    }
    return relative;
}

QString GitRepository::absolutePath(const QString& relativePath) const {
    return QDir::cleanPath(QDir(root_).filePath(relativePath));
}

void GitRepository::scheduleRefresh() {
    if (isValid()) {
        refreshTimer_->start();
    }
}

void GitRepository::run(const QStringList& arguments, Lane lane, QObject* context, Handler handler,
                        const QByteArray& stdinData) {
    if (!isValid()) {
        if (handler) {
            handler(false, {}, tr("Not a Git repository"));
        }
        return;
    }
    Job job;
    job.arguments = arguments;
    job.stdinData = stdinData;
    job.workingDirectory = root_;
    job.context = context;
    job.hasContext = context != nullptr;
    job.handler = std::move(handler);
    enqueue(std::move(job), lane);
}

void GitRepository::enqueue(Job job, Lane lane) {
    queues_[laneIndex(lane)].append(std::move(job));
    startNext(lane);
}

void GitRepository::startNext(Lane lane) {
    const int index = laneIndex(lane);
    while (running_[index] == nullptr && !queues_[index].isEmpty()) {
        auto job = std::make_shared<Job>(queues_[index].takeFirst());
        if (job->hasContext && job->context == nullptr) {
            continue;
        }
        auto* process = new QProcess(this);
        running_[index] = process;
        process->setProcessEnvironment(gitEnvironment(lane));
        process->setWorkingDirectory(job->workingDirectory);
        connect(process, &QProcess::finished, this, [this, lane, process, job](int code, QProcess::ExitStatus status) {
            finishJob(lane, process, *job, status == QProcess::NormalExit && code == 0);
        });
        connect(process, &QProcess::errorOccurred, this, [this, lane, process, job](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                finishJob(lane, process, *job, false);
            }
        });
        process->start(gitExecutable(), job->arguments);
        // 一律關掉標準輸入：git 若想詢問什麼，會讀到結尾而不是一直等
        // Always close standard input: if git wants to ask something it reads end-of-file instead of waiting.
        if (!job->stdinData.isEmpty()) {
            process->write(job->stdinData);
        }
        process->closeWriteChannel();
    }
}

void GitRepository::finishJob(Lane lane, QProcess* process, const Job& job, bool ok) {
    const int index = laneIndex(lane);
    if (running_[index] != process) {
        return;
    }
    running_[index] = nullptr;
    const QByteArray output = process->readAllStandardOutput();
    QString errorText = QString::fromUtf8(process->readAllStandardError());
    if (process->error() == QProcess::FailedToStart) {
        errorText = tr("Could not start git: %1").arg(process->errorString());
    }
    process->deleteLater();
    if (job.handler && (!job.hasContext || job.context != nullptr)) {
        job.handler(ok, output, errorText);
    }
    startNext(lane);
}

void GitRepository::refreshNow() {
    if (!isValid()) {
        return;
    }
    const int generation = generation_;
    run({QStringLiteral("status"), QStringLiteral("--porcelain=v2"), QStringLiteral("--branch"), QStringLiteral("-z")},
        Lane::Read, this, [this, generation](bool ok, const QByteArray& output, const QString& errorText) {
            if (generation != generation_) {
                return;
            }
            if (!ok) {
                emit log(QStringLiteral("git status: %1").arg(errorText.trimmed()));
                return;
            }
            applyStatus(output);
        });
}

void GitRepository::applyStatus(const QByteArray& output) {
    const QString previousHead = status_.headOid;
    status_ = parseGitStatus(output);
    operation_ = detectGitOperation(gitDir_);
    if (status_.headOid != previousHead) {
        emit headChanged();
    }
    emit statusChanged();
}

void GitRepository::runCommand(const QString& title, const QStringList& arguments, const QByteArray& stdinData,
                               std::function<void(bool ok)> then) {
    emit log(QStringLiteral("$ git %1").arg(arguments.join(u' ')));
    run(arguments, Lane::Write, this,
        [this, title, then](bool ok, const QByteArray& output, const QString& errorText) {
            const QString text = (QString::fromUtf8(output) + errorText).trimmed();
            if (!text.isEmpty()) {
                emit log(text);
            }
            emit commandFinished(ok, title, text);
            scheduleRefresh();
            if (then) {
                then(ok);
            }
        },
        stdinData);
}

void GitRepository::fetchHeadText(const QString& absolutePath, QObject* context,
                                  std::function<void(bool ok, const QString& text)> handler) {
    const QString relative = relativePath(absolutePath);
    if (relative.isEmpty() || status_.headOid.isEmpty()) {
        handler(false, {});
        return;
    }
    run({QStringLiteral("cat-file"), QStringLiteral("blob"), QStringLiteral("HEAD:") + relative}, Lane::Read, context,
        [handler](bool ok, const QByteArray& output, const QString&) {
            QString text = ok ? QString::fromUtf8(output) : QString();
            text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
            handler(ok, text);
        });
}

}  // namespace je
