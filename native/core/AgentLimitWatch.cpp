#include "core/AgentLimitWatch.h"

#include "core/Settings.h"
#include "core/WorkerPools.h"

#include <QDir>
#include <QFutureWatcher>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QVersionNumber>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kAnswerMs = 30 * 1000;
// 更早的版本會把 usage 當成要問模型的話 / Earlier versions take "usage" for a prompt to the model.
const QVersionNumber kOldestAntigravity(1, 5, 22);

QThreadPool* limitPool() {
    static QThreadPool* pool = createWorkerPool(1, QThread::LowPriority);
    return pool;
}

}  // namespace

AgentLimitWatch::AgentLimitWatch(QString configFolder, QObject* parent)
    : QObject(parent), configFolder_(std::move(configFolder)), reader_(std::make_shared<AgentLimitReader>(UsageFolders::ofThisComputer(), configFolder_)), timer_(new QTimer(this)), soon_(new QTimer(this)) {
    timer_->setInterval(kReadMs);
    connect(timer_, &QTimer::timeout, this, &AgentLimitWatch::refresh);
    timer_->start();
    soon_->setSingleShot(true);
    soon_->setInterval(kSoonMs);
    connect(soon_, &QTimer::timeout, this, &AgentLimitWatch::refresh);
}

AgentLimitWatch::~AgentLimitWatch() {
    if (process_ != nullptr) {
        process_->disconnect(this);
        tree_->kill(*process_);
        process_->waitForFinished();
    }
}

void AgentLimitWatch::refreshSoon() {
    if (!soon_->isActive()) {
        soon_->start();
    }
}

void AgentLimitWatch::manualRefresh() {
    forceRead_ = true;
    refresh();
}

void AgentLimitWatch::refresh() {
    if (reading_) {
        again_ = true;
        return;
    }
    reading_ = true;
    auto* watcher = new QFutureWatcher<Reading>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        reading_ = false;
        take(watcher->result());
        if (std::exchange(again_, false)) {
            refresh();
        }
    });
    const bool force = std::exchange(forceRead_, false);
    watcher->setFuture(QtConcurrent::run(limitPool(), [reader = reader_, find = antigravity_.isEmpty(), force] {
        return Reading{reader->read(force), reader->usesClaude(), reader->isClaudeConnected(), find ? QStandardPaths::findExecutable(QStringLiteral("agy")) : QString()};
    }));
}

void AgentLimitWatch::take(const Reading& reading) {
    const QList<AgentQuota> quotas = currentQuotas(reading.limits, QDateTime::currentDateTimeUtc());
    const bool isNew = quotas != quotas_ || usesClaude_ != reading.usesClaude || isClaudeConnected_ != reading.isClaudeConnected || (!reading.antigravity.isEmpty() && antigravity_.isEmpty());
    quotas_ = quotas;
    usesClaude_ = reading.usesClaude;
    isClaudeConnected_ = reading.isClaudeConnected;
    if (antigravity_.isEmpty() && !reading.antigravity.isEmpty()) {
        antigravity_ = {reading.antigravity};
    }
    if (isNew) {
        emit changed();
    }
    askWhenDue(reading.limits);
}

bool AgentLimitWatch::asksAntigravity() const {
    return openSettings()->value(settings_keys::kAskAntigravity, false).toBool();
}

void AgentLimitWatch::setAsksAntigravity(bool asks) {
    openSettings()->setValue(settings_keys::kAskAntigravity, asks);
    problem_.clear();
    sinceAsked_.invalidate();
    if (!asks) {
        QFile::remove(QDir(configFolder_).filePath(QLatin1StringView(kAntigravityLimitsFile)));
    }
    emit changed();
    refresh();
}

void AgentLimitWatch::setAntigravity(const QStringList& command) {
    antigravity_ = command;
    isNewEnough_ = false;
    refresh();
}

void AgentLimitWatch::askWhenDue(const QList<AgentLimit>& known) {
    if (process_ != nullptr || antigravity_.isEmpty() || !asksAntigravity() || (sinceAsked_.isValid() && !sinceAsked_.hasExpired(kAskMs))) {
        return;
    }
    // 別的視窗可能剛問過 / Another window may have asked just now.
    const QDateTime recent = QDateTime::currentDateTimeUtc().addMSecs(-kAskMs);
    if (std::none_of(known.cbegin(), known.cend(), [&recent](const AgentLimit& each) { return each.agent == QLatin1StringView(kAntigravity) && each.seen > recent; })) {
        ask();
    }
}

void AgentLimitWatch::ask() {
    sinceAsked_.start();
    if (!isNewEnough_) {
        run({QStringLiteral("--version")}, [this](bool succeeded, const QByteArray& output) {
            static const QRegularExpression number(QStringLiteral("\\d+\\.\\d+\\.\\d+"));
            const QVersionNumber version = QVersionNumber::fromString(number.match(QString::fromUtf8(output)).captured());
            if (!succeeded || version < kOldestAntigravity) {
                fail(tr("Antigravity's limits need version %1 of its CLI or later.").arg(kOldestAntigravity.toString()));
                return;
            }
            isNewEnough_ = true;
            ask();
        });
        return;
    }
    run({QStringLiteral("usage"), QStringLiteral("--output-format"), QStringLiteral("json")}, [this](bool, const QByteArray& output) {
        const QList<AgentLimit> limits = antigravityLimits(output, QDateTime::currentDateTimeUtc());
        if (limits.isEmpty()) {
            fail(tr("Antigravity did not tell its limits. Check that you are signed in with agy."));
            return;
        }
        problem_.clear();
        saveLimits(QDir(configFolder_).filePath(QLatin1StringView(kAntigravityLimitsFile)), limits);
        refresh();
    });
}

void AgentLimitWatch::fail(const QString& problem) {
    if (std::exchange(problem_, problem) != problem) {
        emit changed();
    }
}

void AgentLimitWatch::run(const QStringList& arguments, Answer answer) {
    process_ = new QProcess(this);
    tree_ = std::make_unique<ProcessTree>();
    ProcessTree::prepare(*process_);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // 只是問一下，不要順便更新自己 / It is only being asked, and should not update itself on the occasion.
    environment.insert(QStringLiteral("AGY_CLI_DISABLE_AUTO_UPDATE"), QStringLiteral("true"));
    process_->setProcessEnvironment(environment);
    // 不在專案裡執行，才不會啟動專案設定的 MCP 伺服器 / Not inside a project, whose settings may start MCP servers.
    process_->setWorkingDirectory(configFolder_);
    process_->setStandardInputFile(QProcess::nullDevice());
    connect(process_, &QProcess::started, this, [this] { tree_->attach(*process_); });
    const auto done = [this, answer = std::move(answer)](bool succeeded) {
        if (process_ == nullptr) {
            return;
        }
        QProcess* finished = std::exchange(process_, nullptr);
        // 它啟動的程式可能還留著 / Programs that it started may still be there.
        tree_->kill(*finished);
        finished->disconnect(this);
        finished->deleteLater();
        answer(succeeded, finished->readAllStandardOutput());
    };
    connect(process_, &QProcess::finished, this, [done](int code, QProcess::ExitStatus status) { done(code == 0 && status == QProcess::NormalExit); });
    connect(process_, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done(false);
        }
    });
    QTimer::singleShot(kAnswerMs, process_, [this] { tree_->kill(*process_); });
    process_->start(antigravity_.constFirst(), antigravity_.sliced(1) + arguments);
}

}  // namespace je
