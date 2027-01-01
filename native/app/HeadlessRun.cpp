#include "app/HeadlessRun.h"

#include "core/BeforeLaunch.h"
#include "core/BreakpointStore.h"
#include "core/ConsoleProcess.h"
#include "core/McpProtocol.h"
#include "core/Once.h"
#include "core/PytestResults.h"
#include "core/Settings.h"
#include "ui/RunJobs.h"
#include "ui/SharedDebug.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kMaxSessions = 8;
constexpr qsizetype kOutputTail = 16 * 1024;
constexpr int kExitGraceMs = 2000;
constexpr int kShutdownMs = DebugSession::kStopTimeoutMs + kExitGraceMs;

bool localConfiguration(const RunConfig& config, const McpRunProject& project) {
    const auto cwd = config.workingDirectory.isEmpty() ? project.root : project.resolve(config.workingDirectory);
    if (cwd.isEmpty() || !QFileInfo(cwd).isDir() || (!config.envFile.isEmpty() && project.resolve(config.envFile).isEmpty())) {
        return false;
    }
    for (const auto& task : config.beforeLaunch) {
        if (!task.workingDirectory.isEmpty() && project.resolve(task.workingDirectory).isEmpty()) {
            return false;
        }
    }
    if (config.kind == RunConfig::Kind::Script || config.kind == RunConfig::Kind::Shell) {
        return !project.resolve(config.target).isEmpty();
    }
    if (!isTestKind(config.kind) || config.target.isEmpty()) {
        return true;
    }
    const auto file = QDir::fromNativeSeparators(config.target.section(QStringLiteral("::"), 0, 0));
    if (config.kind == RunConfig::Kind::Unittest && !file.contains(u'/') && !file.endsWith(QLatin1String(".py"))) {
        return true;
    }
    return !project.resolve(QDir(cwd).absoluteFilePath(file)).isEmpty();
}

void prepareLocal(QObject* owner, const McpRunProject& project, const RunConfig& config, std::function<void(RunCommand)> ready) {
    const BeforeLaunchPlan plan = planBeforeLaunch(config, project.configs);
    if (!plan.error.isEmpty()) {
        RunCommand failed;
        failed.error = plan.error;
        ready(std::move(failed));
        return;
    }
    const BeforeLaunchChain::Prepare prepare = [owner, layout = ProjectLayout::load(project.root)](const RunConfig& target, std::function<void(RunCommand)> done) {
        RunPreparation request;
        request.config = target;
        request.layout = layout;
        prepareRun(owner, nullptr, std::move(request), [done = std::move(done)](PreparedRun result) {
            if (result.needsPython) {
                result.command.error = QStringLiteral("The project has no Python interpreter.");
            } else if (!result.error.isEmpty()) {
                result.command.error = result.error;
            } else if (result.command.program.isEmpty()) {
                result.command.error = QStringLiteral("The configuration has no program.");
            }
            done(std::move(result.command));
        });
    };
    auto* chain = new BeforeLaunchChain(plan.steps, project.root, owner);
    chain->setPrepare(prepare);
    QObject::connect(chain, &BeforeLaunchChain::finished, owner, [prepare, config, ready = std::move(ready)](bool ok, const QString& message) {
        if (ok) {
            prepare(config, ready);
        } else {
            RunCommand failed;
            failed.error = message;
            ready(std::move(failed));
        }
    });
    chain->start();
}

}  // namespace

class HeadlessTest final : public QObject {
    Q_OBJECT

public:
    HeadlessTest(int id, const QString& title, QObject* parent) : QObject(parent), runContext_(new QObject(this)) {
        session_.id = id;
        session_.title = title;
    }

    bool finished() const { return session_.state == TestSession::State::Finished; }

    void start(const McpRunProject& project, const RunConfig& config) {
        prepareLocal(runContext_, project, config, [this](RunCommand command) {
            if (!command.error.isEmpty()) {
                finish(command.error);
            } else {
                prepare(command);
            }
        });
    }

    void stop() {
        if (finished()) {
            return;
        }
        cancelled_->store(true);
        if (process_) {
            process_->stop();
        } else {
            delete std::exchange(runContext_, nullptr);
            finish(QStringLiteral("Stopped"));
        }
    }

    void results(const QJsonObject& arguments, const McpDebugTools::Reply& reply) {
        const auto answer = [this, arguments, reply] { reply(mcpTextResult(describeMcpTests(session_, arguments))); };
        const int wait = mcpWaitMilliseconds(arguments);
        if (finished() || !wait) {
            answer();
            return;
        }
        auto* timer = new QTimer(this);
        timer->setSingleShot(true);
        const auto settle = once([timer, answer] {
            timer->deleteLater();
            answer();
        });
        connect(this, &HeadlessTest::settled, timer, settle);
        connect(timer, &QTimer::timeout, timer, settle);
        timer->start(wait);
    }

signals:
    void settled();

private:
    void prepare(const RunCommand& command) {
        auto* watcher = new QFutureWatcher<PreparedTests>(runContext_);
        connect(watcher, &QFutureWatcherBase::finished, runContext_, [this, watcher, command] {
            watcher->deleteLater();
            const auto prepared = watcher->result();
            if (!prepared.invocation.error.isEmpty()) {
                finish(prepared.invocation.error);
            } else {
                launch(command, prepared);
            }
        });
        watcher->setFuture(prepareTests(command.arguments));
    }

    void launch(RunCommand command, const PreparedTests& prepared) {
        command.arguments = prepared.invocation.arguments;
        session_.state = TestSession::State::Running;
        process_ = new ConsoleProcess(command, runContext_, prepared.directory);
        connect(process_, &ConsoleProcess::received, runContext_, [this](const QList<ConsoleSpan>& spans) {
            for (const ConsoleSpan& span : spans) {
                session_.output.append(span.text);
            }
            session_.output = session_.output.right(kOutputTail);
        });
        connect(process_, &ConsoleProcess::finished, runContext_,
                [this, directory = prepared.directory, cwd = command.workingDirectory](int code, bool crashed, const QString& error) {
            process_ = nullptr;
            if (cancelled_->load() || crashed || !error.isEmpty()) {
                finish(error.isEmpty() ? QStringLiteral("Stopped") : error);
            } else {
                readReport(directory, cwd, code);
            }
        });
    }

    void readReport(const ConsoleDirectory& directory, const QString& cwd, int code) {
        auto* watcher = new QFutureWatcher<TestReport>(runContext_);
        connect(watcher, &QFutureWatcherBase::finished, runContext_, [this, watcher, code] {
            auto report = watcher->future().takeResult();
            if (report.state == TestReport::State::TooLarge) {
                finish(QStringLiteral("Test report exceeds the preview limit"));
            } else if (report.state == TestReport::State::Invalid) {
                finish(QStringLiteral("Incomplete or invalid test report"));
            } else if (report.cases.isEmpty()) {
                finish(QStringLiteral("No test results (exit code %1)").arg(code));
            } else {
                session_.output.clear();
                for (TestCaseResult& item : report.cases) {
                    if (item.outcome == TestCaseResult::Outcome::Failed || item.outcome == TestCaseResult::Outcome::Error) {
                        session_.cases.append(std::move(item));
                    }
                }
                const auto& totals = report.summary;
                finish(QStringLiteral("%1 passed, %2 failed, %3 errors, %4 skipped in %5 s")
                           .arg(totals.passed).arg(totals.failed).arg(totals.errors).arg(totals.skipped).arg(totals.seconds, 0, 'f', 2));
            }
        });
        watcher->setFuture(QtConcurrent::run([directory, cwd, cancel = cancelled_] {
            return readTestReport(testReportPath(directory), *cancel, cwd);
        }));
    }

    void finish(const QString& summary) {
        if (runContext_) {
            std::exchange(runContext_, nullptr)->deleteLater();
        }
        session_.state = TestSession::State::Finished;
        session_.output = session_.output.trimmed();
        session_.summary = summary;
        emit settled();
    }

    TestSession session_;
    QObject* runContext_;
    ConsoleProcess* process_ = nullptr;
    std::shared_ptr<std::atomic_bool> cancelled_ = std::make_shared<std::atomic_bool>(false);
};

HeadlessRun::HeadlessRun(const QString& root, McpRunProject::Resolve resolve, QObject* parent)
    : QObject(parent), project_{root, {}, std::move(resolve)}, breakpoints_(new BreakpointStore(this)),
      debug_(new DebugSession(breakpoints_, this)), shared_(new SharedDebug(debug_, this)) {
    const auto settings = openSettings();
    breakpoints_->load(settings->value(projectKey(root, settings_keys::kBreakpoints)).toStringList());
    for (const QString& path : breakpoints_->paths()) {
        if (project_.resolve(path).isEmpty()) {
            breakpoints_->setLines(path, {});
        }
    }
}

bool HeadlessRun::answer(const QString& name, const QJsonObject& arguments, const McpDebugTools::Reply& reply) {
    if (arguments.contains("configuration")) {
        const auto configs = openSettings()->value(projectKey(project_.root, kRunConfigsKey)).toByteArray();
        project_.configs = runConfigsFromJson(QJsonDocument::fromJson(configs).array());
        project_.configs.removeIf([this](const RunConfig& config) { return !localConfiguration(config, project_); });
    }
    if (name == QLatin1String("run_tests")) {
        startTests(arguments, reply);
        return true;
    }
    const bool stop = name == QLatin1String("stop_tests");
    if (stop || name == QLatin1String("get_test_results")) {
        const int id = arguments.value("run_id").toInt();
        HeadlessTest* run = !id && !stop && !runs_.isEmpty() ? runs_.last() : runs_.value(id);
        if (!run) {
            reply(mcpTextResult(QStringLiteral("There is no such run in this session."), true));
        } else if (stop) {
            run->stop();
            reply(mcpTextResult(QStringLiteral("Asked run %1 to stop.").arg(id)));
        } else {
            run->results(arguments, reply);
        }
        return true;
    }
    const auto launch = [this](const RunConfig& config, const QStringList& filters) {
        startDebugging(config, filters);
        return QString();
    };
    const McpDebugTools tools{project_, breakpoints_, debug_, shared_, launch, {}, [this] { cancelDebugPreparation(); }};
    return tools.answer(name, arguments, reply);
}

void HeadlessRun::startTests(const QJsonObject& arguments, const McpDebugTools::Reply& reply) {
    QString error;
    const auto config = project_.select(McpRunProject::Task::Tests, arguments, error);
    if (!config) {
        reply(mcpTextResult(error, true));
        return;
    }
    if (runs_.size() >= kMaxSessions) {
        const auto oldest = std::find_if(runs_.begin(), runs_.end(), [](HeadlessTest* run) { return run->finished(); });
        if (oldest == runs_.end()) {
            reply(mcpTextResult(QStringLiteral("All test slots are busy. Wait for a run or stop one."), true));
            return;
        }
        (*oldest)->deleteLater();
        runs_.erase(oldest);
    }
    const int id = nextId_++;
    auto* run = new HeadlessTest(id, config->name, this);
    runs_.insert(id, run);
    run->start(project_, *config);
    reply(mcpTextResult(QStringLiteral("Started run %1, \"%2\". Read its results with get_test_results.").arg(id).arg(config->name)));
}

void HeadlessRun::startDebugging(const RunConfig& config, const QStringList& filters) {
    preparing_ = new QObject(this);
    prepareLocal(preparing_, project_, configForDebugger(config), [this, config, filters](const RunCommand& command) {
        std::exchange(preparing_, nullptr)->deleteLater();
        if (!command.error.isEmpty()) {
            shared_->abandon(command.error);
            return;
        }
        DebugLaunch request = debugLaunch(project_.root, config, command);
        request.exceptionFilters = filters;
        request.childProcesses = openSettings()->value(settings_keys::kDebugChildProcesses, true).toBool();
        debug_->start(request);
    });
}

void HeadlessRun::cancelDebugPreparation() {
    if (preparing_) {
        delete std::exchange(preparing_, nullptr);
        shared_->abandon(QStringLiteral("Stopped"));
    }
}

void HeadlessRun::shutdown(std::function<void()> done) {
    cancelDebugPreparation();
    const auto finish = once(std::move(done));
    const auto drained = [this, finish] {
        if (!debug_->isActive() && std::all_of(runs_.cbegin(), runs_.cend(), [](const HeadlessTest* run) { return run->finished(); })) {
            finish();
        }
    };
    for (HeadlessTest* run : std::as_const(runs_)) {
        run->stop();
        connect(run, &HeadlessTest::settled, this, drained);
    }
    debug_->stop();
    connect(debug_, &DebugSession::finished, this, drained);
    QTimer::singleShot(kShutdownMs, this, finish);
    drained();
}

}  // namespace je

#include "HeadlessRun.moc"
