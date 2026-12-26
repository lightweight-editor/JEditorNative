#include "ui/TestsPanel.h"

#include "core/AgentHandoff.h"
#include "ui/UiMetrics.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace je {
namespace {
using State = TargetObservation::State;
constexpr int kWidth = 950;
constexpr int kHeight = 540;

QString location(const TargetObservation& test) {
    return test.failureLine < 0 ? QString() : test.failurePath + u':' + QString::number(test.failureLine + 1);
}

QString known(const QString& value) {
    return value.isEmpty() ? TestsPanel::tr("Unknown") : value;
}

QString place(const TargetObservation& test) {
    if (!location(test).isEmpty()) {
        return TestsPanel::tr("Failure at %1:%2").arg(test.failurePath).arg(test.failureLine + 1);
    }
    return test.definitionLine < 0 ? QString() : TestsPanel::tr("Test definition at %1:%2")
        .arg(test.node.section(QStringLiteral("::"), 0, 0)).arg(test.definitionLine + 1);
}

QString statusLabel(ReproductionStatus status) {
    switch (status) {
    case ReproductionStatus::Reproduced: return TestsPanel::tr("Original failure reproduced");
    case ReproductionStatus::NotReproduced: return TestsPanel::tr("Not reproduced");
    case ReproductionStatus::Changed: return TestsPanel::tr("Conditions changed");
    case ReproductionStatus::Unknown: return TestsPanel::tr("Insufficient evidence");
    }
    return {};
}

void fillLines(QTreeWidget* table, const TestConditions& a, const TestConditions& b) {
    auto lines = a.lines;
    lines.insert(b.lines);
    for (auto it = lines.cbegin(); it != lines.cend(); ++it) {
        const int line = it.key();
        if (a.lines.value(line) == b.lines.value(line)) {
            continue;
        }
        auto* row = new QTreeWidgetItem(table, {QString::number(line + 1), a.lines.value(line), b.lines.value(line)});
        if (b.lines.contains(line)) {
            row->setData(0, Qt::UserRole, line);
        }
    }
}

QString outcome(State state) {
    switch (state) {
    case State::Passed: return QStringLiteral("passed");
    case State::Failed: return QStringLiteral("failed");
    case State::Error: return QStringLiteral("error");
    case State::Skipped: return QStringLiteral("skipped");
    default: return {};
    }
}

}  // namespace

QString TestsPanel::projectNode(int number, const QString& id) const {
    const auto it = handoffs_.constFind(number);
    if (it == handoffs_.cend() || !it->console || !it->ids.contains(id) || !validTestNode(id)) {
        return {};
    }
    const auto file = id.section(QStringLiteral("::"), 0, 0);
    const auto path = QDir(it->command.workingDirectory).absoluteFilePath(file);
    const auto node = QDir(integrationRoot(it->command)).relativeFilePath(path) + id.mid(file.size());
    return validTestNode(node) ? node : QString();
}

std::optional<PackageObservation> TestsPanel::handoffObservation(int number, const QString& id) const {
    const auto it = handoffs_.constFind(number);
    if (it == handoffs_.cend() || !it->console || !it->ids.contains(id)) {
        return {};
    }
    const auto sample = it->evidence.value(id).current;
    const auto result = outcome(sample.state);
    if (result.isEmpty() || sample.node != id) {
        return {};
    }
    PackageObservation value{result, sample.began, sample.tree, sample.conditions.testDigest, sample.conditions.configDigest};
    if (sample.failureLine >= 0 && validTestNode(sample.failurePath + QStringLiteral("::location"))) {
        const auto path = QDir(it->command.workingDirectory).absoluteFilePath(sample.failurePath);
        const auto file = QDir(integrationRoot(it->command)).relativeFilePath(path);
        if (validTestNode(file + QStringLiteral("::location"))) {
            value.failurePath = file;
            value.failureLine = sample.failureLine + 1;
        }
    }
    return value;
}

const TestCaseResult* TestsPanel::localTest(const QString& projectId) const {
    const auto* console = static_cast<TestConsole*>(tabs_->currentWidget());
    if (!console || !validTestNode(projectId) || handoffSource(console->session_) != console) {
        return nullptr;
    }
    const auto root = integrationRoot(console->command_);
    const auto path = projectId.section(QStringLiteral("::"), 0, 0);
    const auto file = QDir(console->command_.workingDirectory).relativeFilePath(QDir(root).absoluteFilePath(path));
    const auto id = file + projectId.mid(path.size());
    if (root.isEmpty() || !validTestNode(id)) {
        return nullptr;
    }
    const TestCaseResult* found = nullptr;
    for (const auto& local : console->results_) {
        if (local.nodeId == id) {
            if (found || local.file != file || local.name.isEmpty()) {
                return nullptr;
            }
            found = &local;
        }
    }
    return found;
}

bool TestsPanel::knowsExternalTest(const QString& projectId) const {
    return localTest(projectId) != nullptr;
}

bool TestsPanel::importTest(const QString& projectId, HandoffDraft& draft) const {
    const auto* test = localTest(projectId);
    const auto* console = static_cast<TestConsole*>(tabs_->currentWidget());
    if (!test || !console || draft.purpose == HandoffPurpose::Return || (draft.session && draft.session != console->session_)) {
        return false;
    }
    if (!draft.testIds().contains(test->nodeId)) {
        draft.items.append({HandoffItem::Kind::Failure, test->nodeId, {}, 0, test->nodeId});
    }
    draft.session = console->session_;
    return true;
}

bool TestsPanel::reviewExternalTest(const QString& projectId, const QString& source,
                                    const std::optional<PackageObservation>& observation) {
    const auto* test = localTest(projectId);
    auto* console = static_cast<TestConsole*>(tabs_->currentWidget());
    if (!test || !console) {
        return false;
    }
    const auto id = test->nodeId;
    mergeTests(console, {id}, source);
    auto it = handoffs_.find(selectedHandoff_);
    if (selectedHandoff_ >= 0 || it == handoffs_.end() || it->console != console || !it->ids.contains(id)) {
        return false;
    }
    if (observation) {
        const auto& entry = *observation;
        const auto text = QStringList{source, projectId, entry.outcome, entry.sampled.toLocalTime().toString(Qt::ISODate),
            known(entry.tree), known(entry.testDigest), known(entry.configDigest),
            entry.failurePath.isEmpty() ? QString() : entry.failurePath + u':' + QString::number(entry.failureLine)};
        const auto line = text.join(QStringLiteral(" · "));
        if (!it->external[id].contains(line)) {
            it->external[id].append(line);
        }
    }
    showComparison(id);
    return true;
}

void TestsPanel::addCaseTools(QDialog* view, QTreeWidget* tree) {
    auto* bar = new QDialogButtonBox(view);
    auto* compare = bar->addButton(tr("Compare runs"), QDialogButtonBox::ActionRole);
    auto* measure = bar->addButton(tr("Measure case"), QDialogButtonBox::ActionRole);
    auto* lines = bar->addButton(tr("Changed lines"), QDialogButtonBox::ActionRole);
    auto* errors = new QCheckBox(tr("Errors only"), view);
    view->layout()->addWidget(errors);
    view->layout()->addWidget(bar);
    const auto current = [tree] { return tree->currentItem() ? tree->currentItem()->text(0) : QString(); };
    const auto update = [=, this] {
        const auto group = handoffs_.value(selectedHandoff_);
        const bool knownNode = group.ids.contains(current());
        compare->setEnabled(knownNode);
        lines->setEnabled(knownNode);
        measure->setEnabled(knownNode && rerunHandoffButton_->isEnabled());
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            auto* row = tree->topLevelItem(i);
            const auto state = group.evidence.value(row->text(0)).current.state;
            const bool hide = errors->isChecked() && state != State::Error && state != State::LaunchError && state != State::ProcessError;
            row->setHidden(hide);
        }
    };
    connect(tree, &QTreeWidget::currentItemChanged, view, update);
    connect(errors, &QCheckBox::toggled, view, update);
    connect(tree, &QTreeWidget::itemActivated, view, [this, current] { showComparison(current()); });
    connect(compare, &QPushButton::clicked, view, [this, current] { showComparison(current()); });
    connect(measure, &QPushButton::clicked, view, [this, current] { measureCase(selectedHandoff_, current()); });
    connect(lines, &QPushButton::clicked, view, [this, current] { showCaseLines(selectedHandoff_, current()); });
}

void TestsPanel::showComparison(const QString& id) {
    const int number = selectedHandoff_;
    auto it = handoffs_.find(number);
    if (!caseDialog_ || it == handoffs_.end() || !it->ids.contains(id)) {
        return;
    }
    auto* view = new QDialog(caseDialog_);
    view->setAttribute(Qt::WA_DeleteOnClose);
    view->setWindowTitle(tr("Compare runs"));
    view->resize(scaled(kWidth), scaled(kHeight));
    auto* layout = new QVBoxLayout(view);
    auto& pair = it->comparisons[id];
    auto* status = new QLabel(view);
    status->setObjectName(QStringLiteral("reproductionStatus"));
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    if (pair.location.isEmpty()) {
        pair.location = location(pair.original);
    }
    auto* expected = new QLineEdit(pair.location, view);
    expected->setPlaceholderText(tr("Expected failure location (file.py:line)"));
    auto* description = new QLineEdit(pair.description, view);
    description->setPlaceholderText(tr("Describe the expected failure"));
    layout->addWidget(expected);
    layout->addWidget(description);
    auto* table = new QTreeWidget(view);
    table->setHeaderLabels({tr("Evidence"), tr("Original"), tr("Candidate")});
    table->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->header()->setStretchLastSection(false);
    layout->addWidget(table);
    const auto update = [this, view, number, id] { fillComparison(view, number, id); };
    const auto edit = [=, this] {
        auto group = handoffs_.find(number);
        if (group != handoffs_.end() && group->ids.contains(id)) {
            auto& comparison = group->comparisons[id];
            comparison.location = expected->text();
            comparison.description = description->text();
            emit handoffChanged(number);
        }
    };
    connect(expected, &QLineEdit::textEdited, view, edit);
    connect(description, &QLineEdit::textEdited, view, edit);
    connect(this, &TestsPanel::handoffChanged, view, update);
    connect(this, &TestsPanel::runningChanged, view, update);
    auto* bar = new QDialogButtonBox(QDialogButtonBox::Close, view);
    layout->addWidget(bar);
    connect(bar, &QDialogButtonBox::rejected, view, &QDialog::close);
    for (bool old : {true, false}) {
        auto* run = bar->addButton(old ? tr("Run as original") : tr("Run as candidate"), QDialogButtonBox::ActionRole);
        run->setObjectName(QStringLiteral("assignRun"));
        connect(run, &QPushButton::clicked, view, [this, number, id, old] {
            if (number == selectedHandoff_ && handoffTargets(number).contains(id)) {
                runTargets({id}, old);
            }
        });
    }
    auto* copy = bar->addButton(tr("Copy retest request"), QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, view, [=] {
        QApplication::clipboard()->setText(tr("Retest %1 under the original conditions. %2 %3").arg(id, expected->text(), description->text()));
    });
    connect(table, &QTreeWidget::itemActivated, view, [this, number, id](QTreeWidgetItem* row) {
        const auto target = row->data(0, Qt::UserRole);
        const auto group = handoffs_.value(number);
        if (target.isValid() && group.console && group.ids.contains(id)) {
            emit locationActivated(group.console->absolutePath(id.section(QStringLiteral("::"), 0, 0)), target.toInt(), 0);
        }
    });
    update();
    view->show();
}

void TestsPanel::fillComparison(QDialog* view, int number, const QString& id) {
    const auto group = handoffs_.value(number);
    if (!group.console || !group.ids.contains(id) || selectedHandoff_ != number) {
        view->close();
        return;
    }
    const auto pair = group.comparisons.value(id);
    const auto& a = pair.original;
    const auto& b = pair.candidate;
    const bool valid = sameLocalCommand(group.command, group.console->command_);
    for (auto* run : view->findChildren<QPushButton*>("assignRun")) {
        run->setEnabled(valid && !group.console->isRunning());
    }
    auto status = compareRuns(a, b, pair.location, pair.description);
    if (!valid || group.console->isRunning() || group.unsaved || (!b.tree.isEmpty() && group.latest != b.tree)) {
        status = ReproductionStatus::Unknown;
    }
    auto* label = view->findChild<QLabel*>("reproductionStatus");
    label->setText(id + QStringLiteral(" · ") + (valid ? statusLabel(status) : tr("Configuration changed")));
    auto* table = view->findChild<QTreeWidget*>();
    table->clear();
    new QTreeWidgetItem(table, {tr("Node ID"), known(a.node), known(b.node)});
    auto* report = new QTreeWidgetItem(table, {tr("Result"), describe(a), describe(b)});
    if (b.definitionLine >= 0) {
        report->setData(0, Qt::UserRole, b.definitionLine);
    }
    new QTreeWidgetItem(table, {tr("Location"), place(a), place(b)});
    new QTreeWidgetItem(table, {tr("Version"), known(a.tree), known(b.tree)});
    new QTreeWidgetItem(table, {tr("Test file"), known(a.conditions.testDigest), known(b.conditions.testDigest)});
    new QTreeWidgetItem(table, {tr("Configuration"), known(a.conditions.configDigest), known(b.conditions.configDigest)});
    new QTreeWidgetItem(table, {tr("Fixtures"), known(a.conditions.fixtureDigest), known(b.conditions.fixtureDigest)});
    new QTreeWidgetItem(table, {tr("Sources"), a.conditions.fixtures.join(u'\n'), b.conditions.fixtures.join(u'\n')});
    fillLines(table, a.conditions, b.conditions);
    for (const auto& line : group.external.value(id)) {
        new QTreeWidgetItem(table, {tr("External claim only"), line});
    }
}

QStringList TestsPanel::handoffGaps(int number, const QString& tree, bool requireReproduction, bool requireCoverage,
                                    const QString& target) const {
    QStringList gaps;
    const auto group = handoffs_.value(number);
    if (!target.isEmpty() && !group.ids.contains(target)) {
        return {tr("No local test cases")};
    }
    if (group.ids.isEmpty()) {
        return requireCoverage || requireReproduction ? QStringList{tr("No local test cases")} : gaps;
    }
    for (const auto& id : group.ids) {
        if (!target.isEmpty() && target != id) {
            continue;
        }
        gaps.append(environmentGaps(number, id, tree));
        if (!runPassed(number, id, tree)) {
            gaps.append(id + QStringLiteral(" · ") + tr("Local rerun required"));
        }
        const auto pair = group.comparisons.value(id);
        if (requireReproduction && (pair.candidate.tree != tree || pair.candidate.state != State::Passed
            || compareRuns(pair.original, pair.candidate, pair.location, pair.description) != ReproductionStatus::Reproduced)) {
            gaps.append(id + QStringLiteral(" · ") + tr("Original failure unverified"));
        }
        if (requireCoverage && !hasCoverage(group, id, tree)) {
            gaps.append(id + QStringLiteral(" · ") + tr("Case coverage required"));
        }
    }
    return gaps;
}

}  // namespace je
