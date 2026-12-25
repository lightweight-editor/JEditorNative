#include "core/GitRepository.h"

#include "core/LspTypes.h"
#include "core/ProcessCleanup.h"

#include "core/Settings.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>

#include <algorithm>
#include <memory>

namespace je {

namespace {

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

// git 回報的頂層已解析連結（macOS 的暫存資料夾 /var 會變成 /private/var）。改用專案路徑的寫法指出同一層，
// 編輯器的檔案路徑才算得出相對路徑；兩者本來就一致時沿用 git 的結果。
// git reports the top level with links resolved (macOS's /var becomes /private/var). Spell the same folder the way
// the project path does so editor paths still relate to it; when the two already agree, keep git's answer.
QString topLevelLikeProject(const QString& top, const QString& project) {
    const QString cleaned = QDir::cleanPath(top);
    const QString folder = QDir::cleanPath(QDir(project).absolutePath());
#ifdef Q_OS_WIN
    constexpr auto comparison = Qt::CaseInsensitive;
#else
    constexpr auto comparison = Qt::CaseSensitive;
#endif
    if (folder.compare(cleaned, comparison) == 0 || folder.startsWith(cleaned + u'/', comparison)) {
        return cleaned;
    }
    const QString topKey = pathKey(cleaned);
    const QString projectKey = pathKey(folder);
    if (topKey.isEmpty() || (projectKey != topKey && !projectKey.startsWith(topKey + u'/'))) {
        return cleaned;
    }
    QString result = folder;
    for (auto depth = projectKey.mid(topKey.size()).count(u'/'); depth > 0; --depth) {
        result = QFileInfo(result).path();
    }
    return result;
}

}  // namespace

GitRepository::GitRepository(QObject* parent) : QObject(parent), refreshTimer_(new QTimer(this)) {
    refreshTimer_->setSingleShot(true);
    connect(refreshTimer_, &QTimer::timeout, this, &GitRepository::refreshNow);
}

GitRepository::~GitRepository() {
    cancelled_->store(true);
    for (QProcess*& process : running_) {
        retireProcess(process, this);
    }
}

void GitRepository::setProjectRoot(const QString& root) {
    ++generation_;
    cancelled_->store(true);
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    refreshTimer_->stop();
    queues_[0].clear();
    queues_[1].clear();
    root_.clear();
    gitDir_.clear();
    status_ = {};
    hasStatus_ = false;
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
    job.handler = [this, generation, root](bool ok, const QByteArray& output, const QString&) {
        const QStringList lines = QString::fromUtf8(output).split(u'\n', Qt::SkipEmptyParts);
        if (!ok || generation != generation_ || lines.size() < 2) {
            return;
        }
        root_ = topLevelLikeProject(lines[0].trimmed(), root);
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
        refreshTimer_->start(kRefreshDelayMs);
    }
}

void GitRepository::scheduleQuietRefresh() {
    if (!isValid() || refreshTimer_->isActive()) {
        return;
    }
    const qint64 rest = sinceStatus_.isValid() ? std::min<qint64>(statusMs_ * kRestFactor, kLongestRestMs) - sinceStatus_.elapsed() : 0;
    refreshTimer_->start(static_cast<int>(std::max<qint64>(rest, kRefreshDelayMs)));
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

bool GitRepository::prepareWrite(QObject* context, const SaveAll& saveAll, std::function<void()> retry) {
    if (!isValid()) {
        return false;
    }
    if (!saveAll) {
        return true;
    }
    return saveAll([guard = QPointer(this), target = QPointer(context), expected = checkpoint(), retry] {
        if (!guard || !target || expected != guard->checkpoint()) {
            return;
        }
        auto result = std::make_shared<GitSnapshot>();
        guard->runTask(Lane::Write, target, [result](const GitContext& ctx) { *result = readGitSnapshot(ctx); },
                       [guard, expected, retry, result] {
            if (!result->error.isEmpty() || expected != guard->checkpoint() ||
                result->status.headOid != expected.head || result->status.branch != expected.branch ||
                result->operation != expected.operation) {
                guard->scheduleRefresh();
                emit guard->commandFinished(false, tr("Git"), tr("Repository changed while saving. Review and retry."));
                return;
            }
            retry();
        });
    });
}

void GitRepository::runTask(Lane lane, QObject* context, std::function<void(const GitContext&)> task,
                            std::function<void()> finished) {
    if (!isValid()) {
        return;
    }
    Job job;
    job.context = context;
    job.hasContext = context != nullptr;
    job.task = std::move(task);
    job.finished = std::move(finished);
    enqueue(std::move(job), lane);
}

void GitRepository::enqueue(Job job, Lane lane) {
    job.generation = generation_;
    queues_[laneIndex(lane)].append(std::move(job));
    startNext(lane);
}

void GitRepository::startNext(Lane lane) {
    const int index = laneIndex(lane);
    while (!busy_[index] && running_[index] == nullptr && !queues_[index].isEmpty()) {
        auto job = std::make_shared<Job>(queues_[index].takeFirst());
        if (job->hasContext && job->context == nullptr) {
            continue;
        }
        if (job->task) {
            startTask(lane, job);
            return;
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

void GitRepository::startTask(Lane lane, const std::shared_ptr<Job>& job) {
    busy_[laneIndex(lane)] = true;
    auto* watcher = new QFutureWatcher<void>(this);
    connect(watcher, &QFutureWatcher<void>::finished, this, [this, lane, watcher, job] {
        watcher->deleteLater();
        busy_[laneIndex(lane)] = false;
        if (job->generation == generation_ && (!job->hasContext || job->context) && job->finished) {
            job->finished();
        }
        startNext(lane);
    });
    const GitContext context{gitExecutable(), root_, gitDir_, gitEnvironment(lane), cancelled_};
    watcher->setFuture(QtConcurrent::run([task = job->task, context] { task(context); }));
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
    if (job.generation == generation_ && job.handler && (!job.hasContext || job.context != nullptr)) {
        job.handler(ok, output, errorText);
    }
    startNext(lane);
}

void GitRepository::refreshNow() {
    if (!isValid()) {
        return;
    }
    auto snapshot = std::make_shared<GitSnapshot>();
    auto cost = std::make_shared<qint64>(0);
    runTask(Lane::Read, this,
            [snapshot, cost](const GitContext& ctx) {
                QElapsedTimer timer;
                timer.start();
                *snapshot = readGitSnapshot(ctx);
                *cost = timer.elapsed();
            },
            [this, snapshot, cost] {
                statusMs_ = *cost;
                sinceStatus_.start();
                applyStatus(*snapshot);
            });
}

void GitRepository::applyStatus(const GitSnapshot& snapshot) {
    hasStatus_ = snapshot.error.isEmpty();
    if (!hasStatus_) {
        emit log(QStringLiteral("git status: %1").arg(snapshot.error));
        emit statusChanged();
        return;
    }
    const QString previousHead = status_.headOid;
    status_ = snapshot.status;
    operation_ = snapshot.operation;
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
    auto text = std::make_shared<QString>();
    auto ok = std::make_shared<bool>(false);
    runTask(Lane::Read, context, [relative, text, ok](const GitContext& ctx) {
        const auto result = runGitWorker(ctx, {"cat-file", "blob", QStringLiteral("HEAD:") + relative});
        *ok = result.ok;
        if (result.ok) {
            *text = QString::fromUtf8(result.data).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        }
    }, [handler, text, ok] { handler(*ok, *text); });
}

}  // namespace je
