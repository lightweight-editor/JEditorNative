#include "ui/WorkflowCheckJob.h"

#include "core/BackgroundTasks.h"
#include "core/ConsoleProcess.h"
#include "ui/TestsPanel.h"

#include <QFutureWatcher>
#include <QtConcurrentRun>

#include <utility>

namespace je {
namespace {

using Action = WorkflowCheckAction;
using Status = WorkflowCheckStatus;

}  // namespace

bool WorkflowCheckRequest::baseline() const {
    return action == Action::Discover || action == Action::Before || action == Action::Single || action == Action::Control;
}

SequencePlan WorkflowCheckRequest::order() const {
    if (action == Action::Single) return source.trial.plan.single();
    if (action == Action::Control) return source.trial.plan.targetFirst();
    return source.trial.plan;
}

WorkflowCheckJob::WorkflowCheckJob(TestsPanel* tests, WorkflowChecks::Context context, WorkflowCheckRequest request,
                                   QObject* parent, Finished finished)
    : QObject(parent), tests_(tests), context_(std::move(context)), request_(std::move(request)), finished_(std::move(finished)),
      cancelled_(std::make_shared<std::atomic_bool>(false)) {
    connect(tests, &TestsPanel::sessionSettled, this, &WorkflowCheckJob::testEnded);
    auto* runs = tests->sequences();
    connect(runs, &SequenceRuns::settled, this, [this](int session) { sequenceEnded(session, false); });
    connect(runs, &SequenceRuns::fullSettled, this, [this](int session, bool passed) {
        if (!sequence_ || session != outcome_.session) return;
        if (passed) return sequenceEnded(session, true);
        const auto* console = tests_ ? tests_->consoleForSession(session) : nullptr;
        finish(false, tr("Full test configuration did not pass."), console && console->failed() ? Status::Failed : Status::Unverified);
    });
}

WorkflowCheckJob::~WorkflowCheckJob() {
    cancelled_->store(true);
}

void WorkflowCheckJob::start() {
    sample();
}

void WorkflowCheckJob::cancel() {
    if (!finished_ || cancelled_->exchange(true)) return;
    if (process_) return emit process_->stop();
    if (tests_) {
        if (sequence_ && tests_->sequences()->activeSession() == outcome_.session) {
            tests_->sequences()->stop();
        } else if (auto* console = tests_->consoleForSession(outcome_.session); console && console->isRunning()) {
            console->stop();
        }
    }
    finish(false, tr("Cancelled"));
}

void WorkflowCheckJob::sample() {
    if (!finished_) return;
    if (!tests_ || request_.tree.isEmpty() || context_().unsaved) return finish(false, tr("Save the project and check its version."));
    tests_->sample(this, [this](const QString& tree) {
        if (!finished_) return;
        const auto project = context_();
        if (tree != request_.tree || project.unsaved) return finish(false, tr("Version changed or unavailable"));
        validate(project);
    });
}

void WorkflowCheckJob::validate(const WorkflowCheckContext& project) {
    auto* watcher = new QFutureWatcher<WorkflowCheckPlan>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, project] {
        watcher->deleteLater();
        if (!finished_) return;
        const auto plan = watcher->future().takeResult();
        if (!tests_ || project != context_() || !request_.preview.matches(plan))
            return finish(false, tr("Configuration or files changed. Preview again."));
        if (next_ == plan.commands.size()) return finish(outcome_.passed, outcome_.reason);
        if (paused_ || cancelled_->load()) return finish(false, tr("Cancelled"), Status::Cancelled);
        if (next_ + 1 == plan.commands.size() && plan.tests) {
            ++next_;
            runTests(plan.commands.last());
        } else {
            run(plan.commands.at(next_++));
        }
    });
    const auto mode = next_ == request_.preview.commands.size() ? RunPreparationMode::Preview : RunPreparationMode::Launch;
    watcher->setFuture(QtConcurrent::run([project, binding = request_.binding, check = request_.check, cancel = cancelled_, mode,
                                        nodes = request_.source.trial.plan.nodes] {
        return prepareWorkflowCheck(project, binding, check, *cancel, mode, nodes);
    }));
}

void WorkflowCheckJob::run(const RunCommand& command) {
    auto* process = new ConsoleProcess(command, this);
    process_ = process;
    const auto task = BackgroundTasks::instance().start(process, tr("Local workflow check"), [this] { cancel(); });
    connect(process, &ConsoleProcess::finished, this, [this, process, task](int code, bool crashed, const QString& error) {
        BackgroundTasks::instance().finish(task);
        process->deleteLater();
        process_.clear();
        if (cancelled_->load()) return finish(false, tr("Cancelled"));
        if (!error.isEmpty()) return finish(false, tr("The local command stopped or could not start."));
        launched_ = true;
        if (crashed) return finish(false, tr("The local command stopped or could not start."), Status::Failed);
        if (code != 0) return finish(false, tr("Command %1 failed with exit code %2.").arg(next_).arg(code), Status::Failed);
        if (next_ < request_.preview.commands.size()) return sample();
        complete(true, tr("Local command finished with exit code 0."));
    });
}

void WorkflowCheckJob::runTests(const RunCommand& command) {
    auto* runs = tests_->sequences();
    const auto& source = request_.source;
    sequence_ = request_.check.mode == WorkflowCheck::Mode::Ordered && request_.action != Action::Discover;
    if (sequence_) {
        if (!runs->available(source) || !source.console->matches(command))
            return finish(false, tr("The original local report is unavailable."));
        const bool started = request_.action == Action::Full ? runs->runFull(source) : runs->run(source, request_.order());
        if (!started) return finish(false, tr("Cannot start this order. Check the local report and saved files."));
        outcome_.session = runs->activeSession();
    } else {
        outcome_.session = tests_->announce(request_.title);
        tests_->run(request_.title, command, outcome_.session);
    }
    if (!finished_) return;
    auto* console = tests_->consoleForSession(outcome_.session);
    if (!console) return finish(false, tr("The original local report is unavailable."));
    connect(console, &QObject::destroyed, this, [this] { finish(false, tr("The original local report is unavailable.")); });
}

void WorkflowCheckJob::testEnded(int session) {
    if (!finished_ || sequence_ || session != outcome_.session || !tests_) return;
    const auto* console = tests_->consoleForSession(session);
    if (!console) return finish(false, tr("The original local report is unavailable."));
    if (console->stopped()) return finish(false, tr("Cancelled"), Status::Cancelled);
    if (request_.action == Action::Full) {
        if (!console->fullPassed())
            return finish(false, tr("Full test configuration did not pass."), console->failed() ? Status::Failed : Status::Unverified);
        return complete(true, tr("Full configuration passed."));
    }
    for (auto report : tests_->sequences()->reports()) {
        if (report.trial.session != session || !report.trial.sequence.complete()) continue;
        const auto order = matchWorkflowOrder(request_.check.order, report.nodeMap());
        if (!order.valid()) break;
        // 只保留已配對的節點，不另存整份報告。 / Retain only the matched local nodes.
        report.trial = {};
        report.trial.session = session;
        report.trial.plan = order;
        report.selected = QSet<QString>(order.nodes.cbegin(), order.nodes.cend());
        outcome_.source = report;
        return complete(true, tr("Matched the requested order to the local report."));
    }
    finish(false, tr("Some steps do not match this local pytest report."));
}

void WorkflowCheckJob::sequenceEnded(int session, bool full) {
    if (!finished_ || !sequence_ || session != outcome_.session || !tests_) return;
    if (full) {
        const auto* console = tests_->consoleForSession(session);
        const bool passed = console && console->fullPassed();
        return complete(passed, passed ? tr("Full configuration passed.") : tr("Full test configuration did not pass."));
    }
    const auto sample = tests_->sequences()->sample(session);
    const auto& trial = sample.trial;
    if (trial.cancelled) return finish(false, tr("Cancelled"), Status::Cancelled);
    if (trial.tree != request_.tree || !trial.plan.sameRequest(request_.order()))
        return finish(false, tr("Version changed or unavailable"));
    if (request_.action == Action::Before) {
        if (!trial.sameFailure(trial)) return finish(false, tr("The target failure could not be verified."), Status::Failed);
        return complete(true, tr("Recorded the target failure before the fix."));
    }
    if (trial.status() != TrialStatus::Passed) return finish(false, trialStatusText(trial.status()), Status::Failed);
    complete(true, trialStatusText(trial.status()));
}

void WorkflowCheckJob::complete(bool passed, const QString& reason) {
    if (!passed) return finish(false, reason);
    outcome_.passed = true;
    outcome_.reason = reason;
    sample();
}

void WorkflowCheckJob::finish(bool passed, const QString& reason, Status status) {
    if (!finished_) return;
    const auto* console = tests_ ? tests_->consoleForSession(outcome_.session) : nullptr;
    const bool cancelled = cancelled_->load() || status == Status::Cancelled || (console && console->stopped());
    outcome_.reason = reason;
    if (cancelled) {
        status = Status::Cancelled;
        outcome_.reason = tr("Cancelled");
    } else if (passed && outcome_.session && !console) {
        status = Status::Unverified;
        outcome_.reason = tr("The original local report is unavailable.");
    } else if (passed) {
        status = Status::Passed;
    } else if (!launched_ && !(console && console->launched())) {
        status = Status::NotStarted;
    }
    outcome_.status = status;
    outcome_.passed = status == Status::Passed;
    deleteLater();
    auto done = std::exchange(finished_, {});
    done(request_, outcome_);
}

}  // namespace je
