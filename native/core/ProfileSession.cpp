#include "core/ProfileSession.h"

#include <QFutureWatcher>
#include <QTemporaryDir>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <numeric>
#include <utility>

namespace je {

namespace {

constexpr double kNanosecondsPerSecond = 1e9;

struct PreparedProfile {
    ConsoleDirectory directory;
    ProfileLaunch launch;
};

}  // namespace

BenchmarkStats benchmarkStats(QList<double> seconds) {
    if (seconds.isEmpty()) {
        return {};
    }
    std::sort(seconds.begin(), seconds.end());
    const auto count = seconds.size();
    const auto median = (seconds[(count - 1) / 2] + seconds[count / 2]) / 2;
    const auto mean = std::accumulate(seconds.cbegin(), seconds.cend(), 0.0) / static_cast<double>(count);
    return {seconds.first(), median, mean, seconds.last()};
}

ProfileSession::ProfileSession(Mode mode, int iterations, QObject* parent)
    : QObject(parent), mode_(mode), iterations_(iterations) {}

ProfileSession::~ProfileSession() {
    cancel_->store(true);
}

bool ProfileSession::active() const {
    return state_ == State::Preparing || state_ == State::Running || state_ == State::Reading;
}

void ProfileSession::setProfiler(ProfilerKind profiler) {
    if (state_ == State::Idle) {
        profiler_ = profiler;
    }
}

void ProfileSession::start(const RunConfig& config, RunCommand command, const QString& projectRoot) {
    if (state_ != State::Idle) {
        return;
    }
    const bool profile = mode_ == Mode::Profile;
    const bool validCount = profile ? iterations_ == 1 : iterations_ >= kMinBenchmarkRuns && iterations_ <= kMaxBenchmarkRuns;
    if (!validCount || config.kind == RunConfig::Kind::Shell || command.program.isEmpty() || !command.nativeArguments.isEmpty()) {
        finish(State::Failed, tr("Invalid Python performance test configuration."));
        return;
    }
    const QString name = config.name.isEmpty() ? config.target : config.name;
    const QString title = (profile ? tr("Profile %1") : tr("Benchmark %1")).arg(name);
    job_ = BackgroundTasks::instance().start(this, title, [this] { cancel(); });
    projectRoot_ = projectRoot;
    command_ = std::move(command);
    if (profile) {
        prepare(config);
    } else {
        launch();
    }
}

void ProfileSession::prepare(const RunConfig& config) {
    state_ = State::Preparing;
    auto* watcher = new QFutureWatcher<PreparedProfile>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (cancel_->load()) {
            return;
        }
        auto prepared = watcher->future().takeResult();
        if (!prepared.launch.error.isEmpty()) {
            finish(State::Failed, prepared.launch.error);
            return;
        }
        directory_ = std::move(prepared.directory);
        reportPath_ = std::move(prepared.launch.reportPath);
        command_ = std::move(prepared.launch.command);
        launch();
    });
    watcher->setFuture(createConsoleDirectory(QStringLiteral("profile")).then(
        QtFuture::Launch::Async,
        [config, command = std::move(command_), profiler = profiler_, cancel = cancel_](ConsoleDirectory dir) mutable {
            PreparedProfile result{dir, {}};
            if (!dir->isValid()) {
                result.launch.error = dir->errorString();
            } else if (!cancel->load()) {
                result.launch = prepareProfile(config, std::move(command), dir->path(), profiler);
            }
            return result;
        }));
    emit changed();
}

void ProfileSession::launch() {
    if (cancel_->load()) {
        return;
    }
    state_ = State::Running;
    process_ = new ConsoleProcess(command_, this, directory_);
    connect(process_, &ConsoleProcess::received, this, &ProfileSession::received);
    connect(process_, &ConsoleProcess::finished, this, &ProfileSession::onFinished);
    if (mode_ == Mode::Benchmark) {
        BackgroundTasks::instance().update(job_, static_cast<int>(samples_.size()), iterations_);
    }
    emit changed();
}

void ProfileSession::onFinished(int code, bool crashed, const QString& error) {
    const auto elapsed = process_->elapsedNanoseconds();
    process_->deleteLater();
    process_ = nullptr;
    if (!error.isEmpty() || crashed || code != 0 || elapsed < 0) {
        finish(State::Failed, error.isEmpty() ? tr("Python exited with code %1. See the console.").arg(code) : error);
    } else if (mode_ == Mode::Profile) {
        read();
    } else {
        samples_.append(static_cast<double>(elapsed) / kNanosecondsPerSecond);
        if (samples_.size() >= iterations_) {
            finish(State::Finished);
        } else {
            // 每輪之間可取消，失敗或停止後不再啟動下一個程序。
            // Yield between iterations so a queued cancellation prevents the next launch.
            QTimer::singleShot(0, this, &ProfileSession::launch);
        }
    }
}

void ProfileSession::read() {
    state_ = State::Reading;
    auto* watcher = new QFutureWatcher<ProfileReport>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (cancel_->load()) {
            return;
        }
        report_ = watcher->future().takeResult();
        if (report_.state == ProfileReport::State::Ready) {
            finish(State::Finished);
        } else if (report_.state == ProfileReport::State::TooLarge) {
            finish(State::Failed, tr("Profile exceeds the report size limit."));
        } else {
            finish(State::Failed, tr("Python produced no valid profile report."));
        }
    });
    // 讀取期間保留目錄，就算使用者已關閉分頁也不會提前清除報告。
    // Keep the directory alive through reading, even when the tab closes.
    watcher->setFuture(QtConcurrent::run([directory = directory_, path = reportPath_, working = command_.workingDirectory,
                                           root = projectRoot_, cancel = cancel_] {
        return readProfileReport(path, working, root, *cancel);
    }));
    emit changed();
}

void ProfileSession::sendInput(const QString& line) {
    if (process_) {
        process_->writeInput((line + u'\n').toUtf8());
    }
}

void ProfileSession::cancel() {
    if (!active()) {
        return;
    }
    cancel_->store(true);
    if (process_) {
        process_->disconnect(this);
        process_->stop();
        process_->deleteLater();
        process_ = nullptr;
    }
    finish(State::Cancelled);
}

void ProfileSession::finish(State state, QString error) {
    state_ = state;
    error_ = std::move(error);
    command_ = {};
    directory_.reset();
    BackgroundTasks::instance().finish(job_);
    emit changed();
}

}  // namespace je
