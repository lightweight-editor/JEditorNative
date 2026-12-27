#include "ui/TestsPanel.h"

#include "ui/UiMetrics.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace je {
namespace {
using State = TargetObservation::State;
using Change = TargetEvidence::Change;
constexpr int kDialogWidth = 900;
constexpr int kDialogHeight = 460;
constexpr int kMaxImported = 100;
constexpr int kMaxRetired = 20;
constexpr int kMaxCandidates = 1000;

}  // namespace

QString TestsPanel::describe(const TargetObservation& item) {
    if (!item.session) {
        return {};
    }
    QString label;
    switch (item.state) {
    case State::Passed: label = TestsPanel::tr("Passed"); break;
    case State::Failed: label = TestsPanel::tr("Failed"); break;
    case State::Error: label = TestsPanel::tr("Execution error"); break;
    case State::LaunchError: label = TestsPanel::tr("Launch failed"); break;
    case State::Skipped: label = TestsPanel::tr("Skipped"); break;
    case State::Missing: label = TestsPanel::tr("Not found"); break;
    case State::Cancelled: label = TestsPanel::tr("Handoff tests cancelled"); break;
    case State::Incomplete: label = TestsPanel::tr("Missing or incomplete test report"); break;
    case State::ProcessError: label = TestsPanel::tr("Handoff test process failed"); break;
    case State::Pending: return {};
    }
    return QStringLiteral("%1 · #%2 · %3 · %4 s").arg(label).arg(item.session)
        .arg(item.began.toLocalTime().toString(Qt::ISODate)).arg(item.seconds);
}

namespace {

QString changeLabel(Change change) {
    switch (change) {
    case Change::Fixed: return TestsPanel::tr("Failed → passed");
    case Change::Recovered: return TestsPanel::tr("Execution recovered");
    case Change::Skipped: return TestsPanel::tr("Failed → skipped");
    case Change::Changed: return TestsPanel::tr("Conditions changed");
    case Change::Unknown: return TestsPanel::tr("Insufficient evidence");
    case Change::Added: return TestsPanel::tr("Added");
    case Change::Removed: return TestsPanel::tr("Not found");
    case Change::StillFailed: return TestsPanel::tr("Still failing");
    case Change::Regressed: return TestsPanel::tr("Failed again");
    case Change::None: break;
    }
    return {};
}

QStringList checkedIds(const QTreeWidget& tree) {
    QStringList ids;
    for (int i = 0; i < tree.topLevelItemCount(); ++i) {
        auto* item = tree.topLevelItem(i);
        if (!item->isHidden() && item->checkState(0) == Qt::Checked) {
            ids.append(item->text(0));
        }
    }
    return ids;
}

QDialog* dialog(QWidget* parent, const QString& title) {
    auto* view = new QDialog(parent);
    view->setAttribute(Qt::WA_DeleteOnClose);
    view->setWindowTitle(title);
    view->resize(scaled(kDialogWidth), scaled(kDialogHeight));
    new QVBoxLayout(view);
    return view;
}

QLabel* plainLabel(QDialog* parent, const QString& text) {
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    label->setWordWrap(true);
    parent->layout()->addWidget(label);
    return label;
}

QPushButton* preview(QDialog* parent, const QString& text, const QString& action) {
    auto* area = new QPlainTextEdit(parent);
    area->setReadOnly(true);
    area->setPlainText(text);
    parent->layout()->addWidget(area);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, parent);
    parent->layout()->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, parent, &QDialog::reject);
    return buttons->addButton(action, QDialogButtonBox::ActionRole);
}

}  // namespace

void TestsPanel::recordTargets(Handoff& handoff) {
    const auto& console = *handoff.console;
    const int code = console.exitCode_;
    auto batch = observeTargets(handoff.selected, console.results_, console.session_, console.began_);
    const bool failed = console.totals_.failed || console.totals_.errors;
    const bool validCode = code == (failed ? 1 : 0);
    handoff.complete = !console.stopped_ && validCode && batch.unexpected.isEmpty() && !console.results_.isEmpty()
                       && console.results_.size() == handoff.selected.size();
    handoff.unexpected = batch.unexpected;
    for (const auto& id : handoff.selected) {
        auto observation = batch.targets.value(id);
        observation.conditions = console.conditions_.value(id);
        if (console.stopped_) {
            observation.state = State::Cancelled;
        } else if (code == 4 || code == 5) {
            observation.state = State::Missing;
        } else if (code < 0) {
            observation.state = State::LaunchError;
        } else if (code > 1) {
            observation.state = State::ProcessError;
        } else if (console.results_.isEmpty() || !validCode) {
            observation.state = State::Incomplete;
        }
        handoff.evidence[id].record(observation, false);
        auto& pair = handoff.comparisons[id];
        (handoff.runningOriginal ? pair.original : pair.candidate) = observation;
    }
}

bool TestsPanel::handoffPassed(int number, const QString& nodeId, const QString& tree) const {
    return runPassed(number, nodeId, tree) && environmentGaps(number, nodeId, tree).isEmpty();
}

bool TestsPanel::runPassed(int number, const QString& nodeId, const QString& tree) const {
    const auto it = handoffs_.constFind(number);
    if (it == handoffs_.cend() || !it->console || !it->complete || it->runningOriginal || tree.isEmpty() || it->before != tree
        || (it->plannerConfiguration ? !it->groupRun : it->selected.size() != it->ids.size())
        || (it->plannerConfiguration && it->plannerConfiguration != it->console->configuration_)
        || !sameLocalCommand(it->command, it->console->command_)
        || it->after != tree || it->latest != tree || it->unsaved || (unsaved_ && unsaved_())) {
        return false;
    }
    const auto item = it->evidence.value(nodeId).current;
    return item.session == it->rerun && item.state == State::Passed;
}

bool TestsPanel::handoffVerified(int number, const QString& tree) const {
    const auto ids = handoffTargets(number);
    return !ids.isEmpty() && std::all_of(ids.cbegin(), ids.cend(), [&](const QString& id) {
        return handoffPassed(number, id, tree);
    });
}

QStringList TestsPanel::handoffTargets(int number) const {
    return handoffs_.value(number).ids;
}

int TestsPanel::handoffRevision(int number) const {
    const auto it = handoffs_.constFind(number);
    return it == handoffs_.cend() ? 0 : it->revision;
}

void TestsPanel::debugTarget(const QString& id) {
    const auto it = handoffs_.constFind(selectedHandoff_);
    if (it == handoffs_.cend() || !it->console || it->console->isRunning() || !validTestNode(id)
        || it->evidence.value(id).current.state != State::Failed || !rerunHandoffButton_->isEnabled()) {
        return;
    }
    auto command = it->command;
    command.arguments = singleTestArguments(command.arguments, QDir(command.workingDirectory).absoluteFilePath(id));
    emit debugRequested(command);
}

void TestsPanel::replaceTarget(const QString& id, const QString& candidate) {
    auto it = handoffs_.find(selectedHandoff_);
    if (it == handoffs_.end() || !it->console || it->console->isRunning() || !it->ids.contains(id)
        || it->ids.contains(candidate) || it->evidence.value(id).current.state != State::Missing) {
        return;
    }
    if (!sameLocalCommand(it->command, it->console->command_) || it->console->stopped_
        || it->console->exitCode_ < 0 || it->console->exitCode_ > 1) {
        return;
    }
    const auto replacement = resolveTestList({{}, {}, {candidate}}, it->console->results_);
    if (replacement.isEmpty()) {
        return;
    }
    const auto old = it->evidence.take(id);
    it->comparisons.remove(id);
    it->measurements.remove(id);
    it->external.remove(id);
    it->retired.prepend(QStringLiteral("v%1 · %2 → %3\n%4 · %5").arg(it->revision).arg(
        id, replacement.first(), describe(old.previous), describe(old.current)));
    if (it->retired.size() > kMaxRetired) {
        it->retired.removeLast();
    }
    auto checks = it->environments.take(id);
    for (auto& check : checks) {
        check.group = 0;
    }
    it->environments.insert(replacement.first(), checks);
    it->ids.replace(it->ids.indexOf(id), replacement.first());
    it->sources.insert(replacement.first(), it->sources.take(id));
    ++it->revision;
    it->rerun = 0;
    it->complete = false;
    it->result.clear();
    it->failures.clear();
    it->unexpected.clear();
    refreshHandoff();
    emit handoffTargetReplaced(selectedHandoff_, id, replacement.first());
    emit handoffChanged(selectedHandoff_);
}

void TestsPanel::showCases() {
    const auto it = handoffs_.constFind(selectedHandoff_);
    if (it == handoffs_.cend() || !it->console) {
        return;
    }
    if (caseDialog_) {
        caseDialog_->raise();
        return;
    }
    auto* view = dialog(this, tr("Cases"));
    caseDialog_ = view;
    connect(view, &QDialog::finished, this, [this, view] {
        if (caseDialog_ == view) {
            caseDialog_.clear();
        }
    });
    plainLabel(view, {})->setObjectName(QStringLiteral("caseSummary"));
    auto* tree = new QTreeWidget(view);
    tree->setObjectName(QStringLiteral("handoffCaseList"));
    tree->setHeaderLabels({tr("Node ID"), tr("Result"), tr("Previous result"), tr("Change"), tr("Sources")});
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    view->layout()->addWidget(tree);
    auto* candidates = new QComboBox(view);
    candidates->setObjectName(QStringLiteral("handoffReplacements"));
    candidates->setPlaceholderText(tr("Run the local configuration, then choose a replacement"));
    view->layout()->addWidget(candidates);
    addCaseTools(view, tree);
    auto* actions = new QDialogButtonBox(QDialogButtonBox::Close, view);
    view->layout()->addWidget(actions);
    connect(actions, &QDialogButtonBox::rejected, view, &QDialog::close);
    auto* run = actions->addButton(tr("Rerun checked"), QDialogButtonBox::ActionRole);
    run->setObjectName(QStringLiteral("rerunChecked"));
    auto* debug = actions->addButton(tr("Debug failure"), QDialogButtonBox::ActionRole);
    debug->setObjectName(QStringLiteral("debugHandoff"));
    auto* copy = actions->addButton(tr("Preview checked"), QDialogButtonBox::ActionRole);
    auto* repair = actions->addButton(tr("Confirm replacement"), QDialogButtonBox::ActionRole);
    repair->setObjectName(QStringLiteral("confirmReplacement"));
    const auto current = [tree] { return tree->currentItem() ? tree->currentItem()->text(0) : QString(); };
    connect(run, &QPushButton::clicked, view, [this, tree] { runTargets(checkedIds(*tree)); });
    connect(debug, &QPushButton::clicked, view, [this, current] { debugTarget(current()); });
    connect(copy, &QPushButton::clicked, view, [this, tree] { previewTests(checkedIds(*tree)); });
    connect(repair, &QPushButton::clicked, view, [this, current, candidates] {
        replaceTarget(current(), candidates->currentText());
    });
    const auto update = [=, this] {
        const auto handoff = handoffs_.value(selectedHandoff_);
        const auto state = handoff.evidence.value(current()).current.state;
        const bool ready = rerunHandoffButton_->isEnabled();
        const auto checked = checkedIds(*tree);
        run->setEnabled(ready && !checked.isEmpty());
        copy->setEnabled(!checked.isEmpty() && selectedHandoff_ > 0);
        debug->setEnabled(ready && state == State::Failed);
        candidates->setVisible(state == State::Missing);
        repair->setVisible(state == State::Missing);
        repair->setEnabled(ready && candidates->currentIndex() >= 0);
    };
    connect(tree, &QTreeWidget::currentItemChanged, view, update);
    connect(tree, &QTreeWidget::itemChanged, view, update);
    connect(candidates, &QComboBox::currentIndexChanged, view, update);
    fillCases();
    update();
    view->show();
}

void TestsPanel::fillCases() {
    const auto& handoff = handoffs_.value(selectedHandoff_);
    auto* view = caseDialog_.data();
    auto* tree = view->findChild<QTreeWidget*>("handoffCaseList");
    auto* candidates = view->findChild<QComboBox*>();
    view->findChild<QLabel*>("caseSummary")->setText(QStringLiteral("v%1 · %2").arg(handoff.revision).arg(handoffStatus_->text()));
    const auto selected = tree->currentItem() ? tree->currentItem()->text(0) : QString();
    tree->clear();
    candidates->clear();
    QTreeWidgetItem* focus = nullptr;
    bool missing = false;
    for (const auto& id : handoff.ids) {
        const auto evidence = handoff.evidence.value(id);
        missing |= evidence.current.state == State::Missing;
        QString result = describe(evidence.current);
        if (handoff.rerun && evidence.current.session && evidence.current.session != handoff.rerun) {
            result = tr("Previous result · %1").arg(result);
        }
        auto* item = new QTreeWidgetItem(tree, {id, result, describe(evidence.previous), changeLabel(evidence.change()),
                                                handoff.sources.value(id).join(QStringLiteral(" · "))});
        item->setCheckState(0, evidence.current.state == State::Passed ? Qt::Unchecked : Qt::Checked);
        if (id == selected) {
            focus = item;
        }
    }
    for (const auto& id : handoff.unexpected) {
        new QTreeWidgetItem(tree, {id, tr("Unexpected")});
    }
    for (const auto& retired : handoff.retired) {
        new QTreeWidgetItem(tree, {retired});
    }
    if (missing && !handoff.console->isRunning() && !handoff.console->stopped_
        && sameLocalCommand(handoff.command, handoff.console->command_)) {
        for (const auto& result : handoff.console->results_) {
            if (!handoff.ids.contains(result.nodeId) && validTestNode(result.nodeId)) {
                candidates->addItem(result.nodeId);
                if (candidates->count() == kMaxCandidates) {
                    break;
                }
            }
        }
    }
    candidates->setCurrentIndex(-1);
    tree->setCurrentItem(focus ? focus : tree->topLevelItem(0));
}

void TestsPanel::setIntegrationContext(std::function<QString()> root, std::function<QString()> branch,
                                       std::function<QString()> unsaved) {
    root_ = std::move(root);
    branch_ = std::move(branch);
    unsavedNote_ = std::move(unsaved);
}

QString TestsPanel::integrationRoot(const RunCommand& command) const {
    return root_ ? root_() : command.workingDirectory;
}

QString TestsPanel::integrationLabel(const TestConsole& console) const {
    return QStringList{integrationRoot(console.command_), branch_ ? branch_() : QString(), console.windowTitle(),
                       unsavedNote_ ? unsavedNote_() : QString()}.join(QStringLiteral(" · "));
}

void TestsPanel::previewTests(const QStringList& ids) {
    if (ids.isEmpty() || (transfer_ && transfer_->isVisible())) {
        return;
    }
    const auto handoff = handoffs_.value(selectedHandoff_);
    const auto root = integrationRoot(handoff.command);
    const auto label = QStringLiteral("%1 #%2").arg(QDir(root).dirName()).arg(selectedHandoff_);
    const auto version = QStringLiteral("v%1 %2").arg(handoff.revision).arg(handoff.after);
    TestList list{label, version.trimmed(), {}};
    for (const auto& id : ids) {
        const auto path = id.section(QStringLiteral("::"), 0, 0);
        const auto absolute = QDir(handoff.command.workingDirectory).absoluteFilePath(path);
        list.ids.append(QDir(root).relativeFilePath(absolute) + id.mid(path.size()));
    }
    auto* view = dialog(this, tr("Preview checked"));
    transfer_ = view;
    const auto text = encodeTestList(list);
    auto* copy = preview(view, text, tr("Copy"));
    if (!decodeTestList(text)) {
        copy->setEnabled(false);
        plainLabel(view, tr("Invalid integration test list"));
    }
    connect(copy, &QPushButton::clicked, view, [view, text] {
        QApplication::clipboard()->setText(text);
        view->accept();
    });
    view->show();
}

void TestsPanel::importTests(TestConsole* console) {
    if (transfer_ && transfer_->isVisible()) {
        transfer_->raise();
        return;
    }
    auto* view = dialog(this, tr("Integration tests"));
    transfer_ = view;
    connect(console, &QObject::destroyed, view, &QDialog::close);
    const auto context = integrationLabel(*console);
    plainLabel(view, context);
    const auto text = QApplication::clipboard()->text();
    const auto list = decodeTestList(text);
    auto* add = preview(view, list ? text : QString(), tr("Add tests"));
    add->setObjectName(QStringLiteral("importTests"));
    add->setEnabled(false);
    const auto& command = console->command_;
    const auto module = command.arguments.indexOf(QStringLiteral("-m"));
    for (auto it = handoffs_.cbegin(); it != handoffs_.cend() && it.key() < 0; ++it) {
        if (it->imported && it->console == console && sameLocalCommand(it->command, command)) {
            auto* open = new QPushButton(tr("Show integrated cases"), view);
            view->layout()->addWidget(open);
            connect(open, &QPushButton::clicked, view, [this, view, number = it.key()] {
                view->accept();
                selectHandoff(number);
                showCases();
            });
        }
    }
    if (!console->currentProject_ || console->isRunning() || console->stopped_ || command.remote
        || !command.nativeArguments.isEmpty() || module < 0 || command.arguments.value(module + 1) != QStringLiteral("pytest")
        || console->results_.isEmpty() || console->exitCode_ < 0 || console->exitCode_ > 1) {
        plainLabel(view, tr("Run a local pytest configuration first"));
    } else if (!list || integrationRoot(command).isEmpty()) {
        plainLabel(view, tr("Invalid integration test list"));
    } else {
        auto lookup = *list;
        for (auto& id : lookup.ids) {
            const auto path = id.section(QStringLiteral("::"), 0, 0);
            const auto absolute = QDir(integrationRoot(command)).absoluteFilePath(path);
            id = QDir(command.workingDirectory).relativeFilePath(absolute) + id.mid(path.size());
        }
        const auto ids = resolveTestList(lookup, console->results_);
        if (ids.isEmpty()) {
            plainLabel(view, tr("No exact match. Run the local configuration again."));
        } else {
            add->setEnabled(true);
            const auto source = list->source + u' ' + list->version;
            connect(add, &QPushButton::clicked, console, [this, view, console, ids, source, context, session = console->session_] {
                view->accept();
                if (console->session_ == session && console->currentProject_ && !console->isRunning()
                    && tabs_->currentWidget() == console && integrationLabel(*console) == context) {
                    mergeTests(console, ids, source);
                }
            });
        }
    }
    view->show();
}

void TestsPanel::mergeTests(TestConsole* console, const QStringList& ids, const QString& source) {
    int number = 0;
    for (auto it = handoffs_.cbegin(); it != handoffs_.cend() && it.key() < 0; ++it) {
        if (it->imported && it->console == console && sameLocalCommand(it->command, console->command_)) {
            number = it.key();
            break;
        }
    }
    if (!number) {
        number = --nextIntegration_;
    }
    auto group = handoffs_.value(number);
    group.imported = true;
    group.console = console;
    group.command = console->command_;
    group.baseline = console->lastConfigurationRun_;
    for (const auto& id : ids) {
        if (!group.ids.contains(id)) {
            group.ids.append(id);
        }
        if (!group.sources[id].contains(source)) {
            group.sources[id].append(source);
        }
    }
    if (group.ids.size() > kMaxImported) {
        return;
    }
    if (handoffs_.contains(number) && group.sources != handoffs_.value(number).sources) {
        ++group.revision;
        group.complete = false;
        group.rerun = 0;
        group.result.clear();
        group.failures.clear();
        group.evidence.clear();
        group.unexpected.clear();
    }
    handoffs_.insert(number, group);
    auto& saved = handoffs_[number];
    const auto batch = observeTargets(ids, console->results_, console->session_, console->began_);
    for (const auto& id : ids) {
        if (!saved.evidence.contains(id)) {
            auto local = batch.targets.value(id);
            local.conditions = console->conditions_.value(id);
            saved.evidence[id].record(local, true);
            saved.comparisons[id].candidate = local;
        }
    }
    selectHandoff(number);
    showCases();
}

}  // namespace je
