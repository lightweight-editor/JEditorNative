#include "ui/WorkflowChecks.h"

#include "ui/TestsPanel.h"
#include "ui/WorkflowCheckEvidence.h"

#include <QComboBox>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

namespace je {
namespace {

using Action = WorkflowCheckAction;
using Mode = WorkflowCheck::Mode;
using Plans = QHash<QString, WorkflowCheckPlan>;

struct CheckInput {
    WorkflowCheck task;
    WorkflowCheckBinding binding;
    QStringList nodes;
};

Plans inspectBindings(const QHash<QString, CheckInput>& requests, const WorkflowCheckContext& project,
                      const std::atomic_bool& cancel) {
    Plans plans;
    QHash<QPair<QString, Mode>, WorkflowCheckPlan> cache;
    for (auto it = requests.cbegin(); it != requests.cend() && !cancel.load(); ++it) {
        const auto& [task, selected, nodes] = it.value();
        if (!nodes.isEmpty()) {
            plans.insert(it.key(), prepareWorkflowCheck(project, selected, task, cancel, RunPreparationMode::Preview, nodes));
            continue;
        }
        const auto key = qMakePair(task.slot, task.mode);
        if (!cache.contains(key)) cache.insert(key, prepareWorkflowCheck(project, selected, task, cancel));
        plans.insert(it.key(), cache.value(key));
    }
    return plans;
}

QComboBox* choice(QWidget* parent, const QString& name, const QString& label) {
    auto* combo = new QComboBox(parent);
    combo->setObjectName(name);
    combo->setAccessibleName(label);
    combo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    return combo;
}

QPushButton* button(QWidget* parent, const QString& name, const QString& text) {
    auto* control = new QPushButton(text, parent);
    control->setObjectName(name);
    control->setAutoDefault(false);
    return control;
}

QHBoxLayout* row(std::initializer_list<QWidget*> controls) {
    auto* layout = new QHBoxLayout;
    for (auto* control : controls) layout->addWidget(control);
    return layout;
}

QStringList orderDetails(const WorkflowCheckRequest& request) {
    if (request.check.mode != Mode::Ordered) return {};
    const auto selected = request.action != Action::Full && request.action != Action::Discover;
    const auto order = selected ? request.order() : request.check.order;
    QStringList details;
    details << (selected ? WorkflowChecks::tr("Selected local nodes replace the configuration targets.")
                         : WorkflowChecks::tr("Requested order for comparison only"));
    for (int i = 0; i < order.nodes.size(); ++i) {
        details << QStringLiteral("%1. %2 %3").arg(i + 1).arg(order.nodes.at(i), i == order.target ? WorkflowChecks::tr("(target)") : QString());
    }
    if (selected) {
        const auto& args = request.preview.commands.last().arguments;
        const auto kept = pytestSelectionOptions(args, pytestPrefix(args).size());
        if (!kept.isEmpty()) details << WorkflowChecks::tr("Retained options · %1").arg(kept.join(u' '));
    }
    return details;
}

}  // namespace

struct WorkflowChecks::State {
    WorkflowChecks* view;
    QPointer<TestsPanel> tests;
    Context context;
    WorkflowDefinition plan;
    QString run;
    QString root;
    QString step;
    bool ready = false;
    bool active = false;
    bool editing = false;
    quint64 epoch = 0;
    quint64 revision = 0;
    quint64 token = 0;
    quint64 awaiting = 0;
    QHash<quint64, QPair<QString, bool>> revoked;
    QHash<QString, WorkflowCheckBinding> bindings;
    QHash<QString, WorkflowCheckEvidence> evidence;
    std::optional<WorkflowCheckRequest> prepared;
    QPointer<WorkflowCheckJob> job;
    std::shared_ptr<std::atomic_bool> pending;
    std::shared_ptr<std::atomic_bool> retired = std::make_shared<std::atomic_bool>(false);

    QLabel* heading;
    QComboBox* configs;
    QPushButton* edit;
    QWidget* custom;
    QLineEdit* program;
    QLineEdit* arguments;
    QLineEdit* directory;
    QComboBox* actions;
    QPlainTextEdit* details;
    QPushButton* preview;
    QPushButton* confirm;
    QPushButton* stop;
    QPushButton* review;
    QComboBox* reports;
    QPushButton* report;

    State(WorkflowChecks* owner, TestsPanel* panel, Context read);
    ~State();
    const WorkflowCheck* check() const;
    WorkflowCheckBinding binding() const;
    Action action() const;
    void controls();
    void connections();
    void bind();
    void loadBinding();
    void showActions();
    void showReports(const WorkflowCheckEvidence& proof);
    void refresh();
    void explain();
    void invalidate();
    void prepare();
    void preparedCheck(WorkflowCheckRequest request);
    void request();
    void launch(const QString& attempt, const QString& tree);
    void finish(const WorkflowCheckRequest& request, const WorkflowCheckOutcome& outcome);
    void confirmReview();
    void openReport();
    void sample(const QString& tree, QObject* lifetime, std::function<void(Results)> done);
};

WorkflowChecks::State::State(WorkflowChecks* owner, TestsPanel* panel, Context read)
    : view(owner), tests(panel), context(std::move(read)) {
    controls();
    connections();
    refresh();
}

WorkflowChecks::State::~State() {
    retired->store(true);
    if (pending) pending->store(true);
}

void WorkflowChecks::State::controls() {
    heading = new QLabel(view);
    heading->setWordWrap(true);
    heading->setTextFormat(Qt::PlainText);
    configs = choice(view, "workflowConfig", tr("Local configuration"));
    edit = button(view, "workflowEditConfig", tr("Edit configurations…"));
    custom = new QWidget(view);
    program = new QLineEdit(custom);
    program->setObjectName("workflowProgram");
    arguments = new QLineEdit(custom);
    arguments->setObjectName("workflowArguments");
    arguments->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    directory = new QLineEdit(custom);
    directory->setObjectName("workflowDirectory");
    directory->setPlaceholderText(tr("Project root"));
    auto* form = new QFormLayout(custom);
    form->setContentsMargins(0, 0, 0, 0);
    form->addRow(tr("Program"), program);
    form->addRow(tr("Arguments"), arguments);
    form->addRow(tr("Working directory"), directory);
    actions = choice(view, "workflowCheckAction", tr("Check action"));
    details = new QPlainTextEdit(view);
    details->setObjectName("workflowCheckDetails");
    details->setAccessibleName(tr("Check details"));
    details->setReadOnly(true);
    details->setTabChangesFocus(true);
    preview = button(view, "workflowPreviewCheck", tr("Preview"));
    confirm = button(view, "workflowConfirmCheck", tr("Confirm and run"));
    stop = button(view, "workflowStopCheck", tr("Cancel"));
    review = button(view, "workflowReviewCheck", tr("Confirm review"));
    review->setToolTip(tr("I reviewed the test changes and counterexamples"));
    review->setAccessibleName(review->toolTip());
    reports = choice(view, "workflowReports", tr("Local reports"));
    report = button(view, "workflowReport", tr("Open report"));
    auto* layout = new QVBoxLayout(view);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(heading);
    layout->addLayout(row({configs, edit}));
    layout->addWidget(custom);
    layout->addWidget(actions);
    layout->addWidget(details, 1);
    layout->addLayout(row({preview, confirm}));
    layout->addWidget(stop);
    layout->addWidget(review);
    layout->addLayout(row({reports, report}));
}

void WorkflowChecks::State::connections() {
    connect(configs, &QComboBox::currentIndexChanged, view, [this] { bind(); });
    for (auto* field : {program, arguments, directory}) connect(field, &QLineEdit::textChanged, view, [this] { bind(); });
    connect(edit, &QPushButton::clicked, view, [this] {
        invalidate();
        const QPointer guard(view);
        emit view->editConfigsRequested();
        if (!guard) return;
        loadBinding();
        refresh();
        emit view->changed();
    });
    connect(actions, &QComboBox::currentIndexChanged, view, [this] {
        invalidate();
        refresh();
    });
    connect(preview, &QPushButton::clicked, view, [this] { prepare(); });
    connect(confirm, &QPushButton::clicked, view, [this] { request(); });
    connect(stop, &QPushButton::clicked, view, &WorkflowChecks::cancel);
    connect(review, &QPushButton::clicked, view, [this] { confirmReview(); });
    connect(report, &QPushButton::clicked, view, [this] { openReport(); });
    if (!tests) return;
    connect(tests->sequences(), &SequenceRuns::projectReset, view, &WorkflowChecks::reset);
    connect(tests->sequences(), &SequenceRuns::changed, view, [this] {
        if (job || evidence.isEmpty()) return;
        // 另一份報告不該撤銷無關的預覽。 / Preserve previews unrelated to a report change.
        if (check() && check()->mode == Mode::Ordered) {
            const QSignalBlocker blocker(actions);
            const auto previous = actions->currentData();
            showActions();
            const auto index = actions->findData(previous);
            if (index < 0) invalidate();
            else actions->setCurrentIndex(index);
        }
        refresh();
        emit view->changed();
    }, Qt::QueuedConnection);
}

const WorkflowCheck* WorkflowChecks::State::check() const {
    const auto* selected = plan.find(step);
    return selected ? selected->check() : nullptr;
}

WorkflowCheckBinding WorkflowChecks::State::binding() const {
    return check() ? bindings.value(check()->slot) : WorkflowCheckBinding{};
}

Action WorkflowChecks::State::action() const {
    const auto name = actions->currentData().toString();
    if (name == "full") return Action::Full;
    if (name == "before") return Action::Before;
    if (name == "single") return Action::Single;
    if (name == "control") return Action::Control;
    if (name == "after") return Action::After;
    if (name == "discover") return Action::Discover;
    return Action::Local;
}

void WorkflowChecks::State::bind() {
    const auto* task = check();
    if (editing || !task || job) return;
    WorkflowCheckBinding selected = configs->currentData().toString();
    if (configs->currentData().typeId() == QMetaType::Int) {
        BeforeLaunchTask local;
        local.program = program->text().trimmed();
        local.arguments = arguments->text();
        local.workingDirectory = directory->text().trimmed();
        selected = local;
    }
    invalidate();
    if (selected != binding()) {
        ++revision;
        bindings.insert(task->slot, selected);
        for (const auto& item : std::as_const(plan.steps)) {
            if (item.check() && item.check()->slot == task->slot) evidence.remove(item.id);
        }
    }
    custom->setVisible(std::holds_alternative<BeforeLaunchTask>(selected));
    showActions();
    refresh();
    emit view->changed();
}

void WorkflowChecks::State::loadBinding() {
    editing = true;
    const auto* task = check();
    const auto selected = binding();
    const auto* local = std::get_if<BeforeLaunchTask>(&selected);
    configs->clear();
    configs->addItem(tr("Choose a configuration…"), QString());
    if (task && task->mode == Mode::Local) configs->addItem(tr("Local program"), -1);
    const auto project = context();
    for (const auto& item : project.configs) configs->addItem(workflowConfigLabel(item.name), item.name);
    const auto index = local ? configs->findData(-1) : configs->findData(std::get<QString>(selected));
    configs->setCurrentIndex(qMax(0, index));
    custom->setVisible(local != nullptr);
    program->setText(local ? local->program : QString());
    arguments->setText(local ? local->arguments : QString());
    directory->setText(local ? local->workingDirectory : QString());
    editing = false;
    showActions();
}

void WorkflowChecks::State::showActions() {
    const QSignalBlocker blocker(actions);
    actions->clear();
    const auto* task = check();
    if (!task) return;
    if (task->mode == Mode::Local) return actions->addItem(tr("Run local check"), "local");
    if (task->mode == Mode::Full) return actions->addItem(tr("Run full configuration"), "full");
    actions->addItem(tr("Match nodes with a full local run"), "discover");
    const auto proof = evidence.value(step);
    if (!tests || !tests->sequences()->available(proof.source)) return;
    actions->addItem(tr("Record failure before the fix"), "before");
    actions->addItem(tr("Run target alone"), "single");
    actions->addItem(tr("Run target first"), "control");
    const auto before = tests->sequences()->sample(proof.rule.before);
    if (!tests->sequences()->available(before)) return actions->setCurrentIndex(actions->findData("before"));
    actions->addItem(tr("Rerun the original order"), "after");
    const auto rerun = tests->sequences()->sample(proof.rule.after);
    const bool after = tests->sequences()->available(rerun) && rerun.counterexample < proof.rule.after;
    if (after) actions->addItem(tr("Run full configuration"), "full");
    actions->setCurrentIndex(actions->findData(after ? "full" : "after"));
}

void WorkflowChecks::State::showReports(const WorkflowCheckEvidence& proof) {
    const auto previous = reports->currentData().toInt();
    reports->clear();
    const auto add = [this](int session, const QString& label) {
        if (!session || reports->findData(session) >= 0) return;
        reports->addItem(QStringLiteral("#%1 · %2").arg(session).arg(label), session);
    };
    add(proof.recent, tr("Latest"));
    add(proof.rule.before, tr("Before the fix"));
    add(proof.rule.after, tr("After the fix"));
    add(proof.rule.control, tr("Target first"));
    add(proof.single, tr("Target alone"));
    add(proof.full, tr("Full configuration"));
    if (tests) {
        add(tests->sequences()->sample(proof.rule.after).counterexample, tr("Counterexample"));
        if (const auto* console = tests->consoleForSession(proof.full)) add(console->newerFailure(), tr("Counterexample"));
    }
    reports->setCurrentIndex(qMax(0, reports->findData(previous)));
    reports->setVisible(reports->count() > 0);
    report->setVisible(reports->count() > 0);
}

void WorkflowChecks::State::refresh() {
    const auto* task = check();
    const auto proof = evidence.value(step);
    const bool idle = !job && !awaiting && !pending;
    heading->setText(task ? tr("Local configuration for %1").arg(task->slot) : tr("Select a check."));
    configs->setEnabled(task && idle);
    edit->setEnabled(task && idle);
    custom->setEnabled(idle);
    actions->setEnabled(task && idle);
    preview->setEnabled(task && idle && tests);
    confirm->setEnabled(idle && prepared && active && !run.isEmpty() && (ready || prepared->baseline()));
    const bool cancellable = !idle || prepared.has_value();
    stop->setVisible(cancellable);
    stop->setEnabled(cancellable);
    const auto native = tests && proof.rule.after ? tests->sequences()->review(proof.rule, proof.last.tree) : SequenceReview{};
    const bool needsReview = !native.confirmation.isEmpty() && native.confirmation != proof.rule.reviewed;
    review->setVisible(needsReview);
    review->setEnabled(needsReview && idle && ready && active);
    showReports(proof);
    if (idle && !prepared) explain();
}

void WorkflowChecks::State::explain() {
    const auto* task = check();
    if (!task) return details->clear();
    const auto issue = workflowBindingProblem(context(), binding(), *task);
    if (!issue.isEmpty()) return details->setPlainText(issue);
    const auto proof = evidence.value(step);
    QStringList lines;
    if (!active) lines << tr("Preview only. This workflow is inactive.");
    if (!ready) lines << tr("Complete the prerequisites before verification.");
    if (!proof.summary.isEmpty()) lines << proof.summary;
    if (const auto* console = tests ? tests->consoleForSession(proof.full) : nullptr; console && console->newerFailure()) {
        lines << QStringLiteral("#%1 · %2").arg(console->newerFailure()).arg(tr("Counterexample"))
              << tr("Run the full configuration on this version.");
    }
    if (!proof.last.tree.isEmpty()) lines << tr("Saved version · %1").arg(proof.last.tree);
    if (task->mode == Mode::Ordered) {
        lines << tr("Requested") << task->order.nodes.join(QStringLiteral(" → ")) << tr("Target step %1").arg(task->order.target + 1);
        if (tests && proof.rule.before) lines << tests->sequences()->review(proof.rule, proof.last.tree).details;
        else lines << tr("Match the local nodes and record a failure before changing the code.");
    }
    if (proof.summary.isEmpty()) lines << tr("Preview and run the local check.");
    const auto text = lines.join(u'\n');
    if (details->toPlainText() != text) details->setPlainText(text);
}

void WorkflowChecks::State::invalidate() {
    if (pending) pending->store(true);
    pending.reset();
    if (awaiting && prepared) {
        ++revision;
        revoked.insert(awaiting, {prepared->step, prepared->baseline()});
    }
    prepared.reset();
    awaiting = 0;
}

void WorkflowChecks::State::prepare() {
    if (!check() || pending || awaiting || job || !tests) return;
    invalidate();
    WorkflowCheckRequest request;
    request.step = step;
    request.binding = binding();
    request.check = *check();
    request.action = action();
    const auto& proof = evidence.value(step);
    if (request.action != Action::Discover) request.source = proof.source;
    request.title = proof.title.isEmpty() ? tr("Workflow · %1 · #%2").arg(step).arg(tests->sessionBoundary() + 1) : proof.title;
    const auto project = context();
    if (project.layout.root() != root) return details->setPlainText(tr("The project changed. Reopen the workflow."));
    pending = std::make_shared<std::atomic_bool>(false);
    details->setPlainText(tr("Preparing preview…"));
    refresh();
    auto* watcher = new QFutureWatcher<WorkflowCheckPlan>(view);
    connect(watcher, &QFutureWatcherBase::finished, view, [this, watcher, project, request, guard = pending]() mutable {
        watcher->deleteLater();
        if (guard != pending) return;
        pending.reset();
        request.preview = watcher->future().takeResult();
        if (project != context()) request.preview.error = tr("Configuration or files changed. Preview again.");
        preparedCheck(std::move(request));
    });
    watcher->setFuture(QtConcurrent::run([project, selected = request.binding, task = request.check, cancel = pending,
                                        nodes = request.source.trial.plan.nodes] {
        return prepareWorkflowCheck(project, selected, task, *cancel, RunPreparationMode::Preview, nodes);
    }));
}

void WorkflowChecks::State::preparedCheck(WorkflowCheckRequest request) {
    const auto& launch = request.preview;
    if (!launch.valid()) {
        refresh();
        return details->setPlainText(launch.error);
    }
    if (request.check.mode == Mode::Ordered && request.action != Action::Discover
        && (launch.configuration != evidence.value(step).configuration || !tests || !tests->sequences()->available(request.source)
            || !request.source.console->matches(launch.commands.last()))) {
        refresh();
        return details->setPlainText(tr("Configuration changed. Match the local nodes again."));
    }
    if (request.check.mode == Mode::Ordered && request.action == Action::Full
        && launch.sources != evidence.value(step).afterSources) {
        refresh();
        actions->setCurrentIndex(actions->findData("after"));
        return details->setPlainText(tr("Run the same order on the current saved version."));
    }
    QStringList lines;
    if (!active) lines << tr("Preview only. This workflow is inactive.");
    else if (!ready && !request.baseline()) lines << tr("Complete the prerequisites before verification.");
    lines << tr("These programs may change files or use the network. Review every command before running.");
    lines << actions->currentText() << orderDetails(request) << launch.preview;
    if (launch.tests) lines << tr("Tests use the local runner and a temporary report.");
    details->setPlainText(lines.join(u'\n'));
    prepared = std::move(request);
    refresh();
}

void WorkflowChecks::State::request() {
    if (!prepared || !active || awaiting || job || run.isEmpty() || (!ready && !prepared->baseline())) return;
    const auto project = context();
    if (project.unsaved || project.remote || project.layout.root() != root) {
        invalidate();
        refresh();
        return details->setPlainText(tr("Save the project and check its version."));
    }
    ++revision;
    awaiting = ++token;
    refresh();
    emit view->launchRequested(step, prepared->baseline(), awaiting);
}

void WorkflowChecks::State::launch(const QString& attempt, const QString& tree) {
    auto request = std::move(*prepared);
    ++revision;
    awaiting = 0;
    invalidate();
    if (attempt.isEmpty() || !tests) {
        refresh();
        return details->setPlainText(tr("Launch not authorized. Preview again."));
    }
    request.attempt = attempt;
    request.tree = tree;
    const auto current = epoch;
    job = new WorkflowCheckJob(tests, context, std::move(request), view, [this, current](const auto& request, const auto& outcome) {
        if (epoch == current) finish(request, outcome);
    });
    details->appendPlainText(tr("Running…"));
    refresh();
    job->start();
}

void WorkflowChecks::State::finish(const WorkflowCheckRequest& request, const WorkflowCheckOutcome& outcome) {
    job.clear();
    ++revision;
    evidence[request.step].record(request, outcome);
    if (step == request.step) showActions();
    refresh();
    if (step == request.step) reports->setCurrentIndex(0);
    const QPointer guard(view);
    emit view->settled(request.step, request.attempt, request.baseline(), outcome.passed, outcome.reason,
                       outcome.session, outcome.status);
    if (guard) emit guard->changed();
}

void WorkflowChecks::State::confirmReview() {
    if (!active || !ready || !tests || pending || job || awaiting || !evidence.contains(step)) return;
    const auto proof = evidence.value(step);
    const auto confirmation = tests->sequences()->review(proof.rule, proof.last.tree).confirmation;
    if (confirmation.isEmpty()) return;
    invalidate();
    pending = std::make_shared<std::atomic_bool>(false);
    refresh();
    tests->sample(view, [this, confirmation, guard = pending](const QString& tree) {
        if (guard != pending || !tests) return;
        pending.reset();
        auto& current = evidence[step];
        if (!context().unsaved && current.last.tree == tree
            && tests->sequences()->review(current.rule, tree).confirmation == confirmation) {
            current.rule.reviewed = confirmation;
            ++revision;
            refresh();
            emit view->changed();
        } else {
            refresh();
            details->setPlainText(tr("Version changed or unavailable"));
        }
    });
}

void WorkflowChecks::State::openReport() {
    const int session = reports->currentData().toInt();
    if (tests && session && (tests->showSession(session) || tests->sequences()->openTrial(session))) {
        emit view->showTestsRequested();
    } else {
        details->setPlainText(tr("The original local report is unavailable."));
    }
}

void WorkflowChecks::State::sample(const QString& tree, QObject* lifetime, std::function<void(Results)> done) {
    const auto project = context();
    const auto captured = revision;
    const QString running = job ? job->step() : awaiting && prepared ? prepared->step : QString();
    QHash<QString, CheckInput> requests;
    Results values;
    bool canPass = false;
    for (const auto& item : std::as_const(plan.steps)) {
        const auto* task = item.check();
        if (!task) continue;
        auto& value = values[item.id];
        const auto selected = bindings.value(task->slot);
        value.reason = workflowBindingProblem(project, selected, *task);
        if (!value.reason.isEmpty()) continue;
        if (tree.isEmpty() || project.layout.root() != root || project.unsaved) value.reason = tr("Save the project and check its version.");
        else if (!evidence.contains(item.id)) value.reason = item.id == running ? tr("Running…") : tr("Preview and run the local check.");
        else {
            const auto proof = evidence.value(item.id);
            canPass = canPass || proof.last.passed || proof.full;
            requests.insert(item.id, {*task, selected, proof.source.trial.plan.nodes});
        }
    }
    if (requests.isEmpty()) return done(values);
    auto* watcher = new QFutureWatcher<Plans>(view);
    auto deliver = [this, captured, project, guard = QPointer(lifetime), current = epoch, tree, values, running,
                    done = std::move(done)](const Plans& plans, const QString& fresh) mutable {
        if (!guard || epoch != current) return;
        const bool stale = tree != fresh || captured != revision || project != context();
        for (auto it = plans.cbegin(); it != plans.cend(); ++it) {
            if (stale) values[it.key()].reason = tr("Version changed or unavailable");
            else values[it.key()] = evidence.value(it.key()).assess(tests, *plan.find(it.key())->check(), tree, it.value());
        }
        if (!stale && plans.contains(running)) {
            values[running].passed = false;
            values[running].reason = tr("Running…");
        }
        done(values);
    };
    connect(watcher, &QFutureWatcherBase::finished, view, [this, watcher, tree, canPass, current = epoch, deliver = std::move(deliver)]() mutable {
        watcher->deleteLater();
        if (current != epoch) return;
        const auto plans = watcher->future().takeResult();
        if (!canPass || !tests) return deliver(plans, tree);
        tests->sample(view, [deliver = std::move(deliver), plans](const QString& fresh) mutable { deliver(plans, fresh); });
    });
    watcher->setFuture(QtConcurrent::run([requests = std::move(requests), project, cancel = retired] {
        return inspectBindings(requests, project, *cancel);
    }));
}

WorkflowChecks::WorkflowChecks(TestsPanel* tests, Context context, QWidget* parent)
    : QWidget(parent), state_(std::make_unique<State>(this, tests, std::move(context))) {}

WorkflowChecks::~WorkflowChecks() = default;

void WorkflowChecks::reset() {
    auto& state = *state_;
    ++state.epoch;
    ++state.revision;
    state.invalidate();
    state.revoked.clear();
    state.retired->store(true);
    state.retired = std::make_shared<std::atomic_bool>(false);
    if (state.job) state.job->cancel();
    state.job.clear();
    state.active = false;
    state.ready = false;
    state.run.clear();
    state.step.clear();
    state.root.clear();
    state.bindings.clear();
    state.evidence.clear();
    state.plan = {};
    state.loadBinding();
    state.refresh();
}

void WorkflowChecks::setRun(const QString& runId, const WorkflowDefinition& plan, bool keepBindings) {
    auto& state = *state_;
    const auto root = state.context().layout.root();
    const auto previous = keepBindings && state.root == root ? state.bindings : QHash<QString, WorkflowCheckBinding>{};
    reset();
    state.plan = plan;
    state.root = root;
    state.run = runId;
    for (const auto& item : plan.steps) {
        if (item.check() && previous.contains(item.check()->slot))
            state.bindings.insert(item.check()->slot, previous.value(item.check()->slot));
    }
}

void WorkflowChecks::selectStep(const QString& stepId, bool ready, bool active) {
    auto& state = *state_;
    const bool different = state.step != stepId;
    if (different || (state.ready && !ready) || (state.active && !active)) state.invalidate();
    state.step = stepId;
    state.ready = ready;
    if (different) state.loadBinding();
    setActive(active);
}

void WorkflowChecks::setActive(bool active) {
    auto& state = *state_;
    if (state.active && !active) {
        state.invalidate();
        if (state.job) state.job->pause();
    }
    state.active = active;
    state.refresh();
}

QString WorkflowChecks::bindingProblem() const {
    const auto& state = *state_;
    const auto project = state.context();
    for (const auto& item : state.plan.steps) {
        if (const auto* task = item.check()) {
            const auto issue = workflowBindingProblem(project, state.bindings.value(task->slot), *task);
            if (!issue.isEmpty()) return issue;
        }
    }
    return {};
}

bool WorkflowChecks::allBound() const {
    return bindingProblem().isEmpty();
}

bool WorkflowChecks::busy() const {
    return state_->awaiting || state_->job || state_->pending;
}

void WorkflowChecks::cancel() {
    auto& state = *state_;
    if (state.job) return state.job->cancel();
    state.invalidate();
    state.refresh();
    state.details->setPlainText(tr("Cancelled"));
}

void WorkflowChecks::authorize(quint64 token, const QString& attemptId, const QString& tree) {
    if (state_->revoked.contains(token)) {
        const auto [step, baseline] = state_->revoked.take(token);
        if (!attemptId.isEmpty()) emit settled(step, attemptId, baseline, false, tr("Cancelled"), 0, WorkflowCheckStatus::Cancelled);
        return;
    }
    if (!token || !state_->active || token != state_->awaiting || !state_->prepared) return;
    state_->launch(attemptId, tree);
}

void WorkflowChecks::verify(const QString& tree, QObject* lifetime, std::function<void(Results)> done) {
    state_->sample(tree, lifetime ? lifetime : this, std::move(done));
}

}  // namespace je
