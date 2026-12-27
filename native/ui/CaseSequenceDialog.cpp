#include "ui/CaseSequenceDialog.h"

#include "ui/TestsPanel.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QInputDialog>
#include <QTextDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace je {
namespace {

constexpr int kDialogWidth = 940;
constexpr int kDialogHeight = 640;
constexpr int kId = Qt::UserRole;
constexpr int kTarget = Qt::UserRole + 1;
constexpr int kSeconds = Qt::UserRole + 2;
constexpr int kSequenceColumn = 3;

QPlainTextEdit* pane(QBoxLayout* layout, const QString& name) {
    auto* text = new QPlainTextEdit;
    text->setObjectName(name);
    text->setReadOnly(true);
    layout->addWidget(text, 1);
    return text;
}

QPushButton* action(QBoxLayout* layout, const QString& label, const QString& name, std::function<void()> task) {
    auto* button = new QPushButton(label);
    button->setObjectName(name);
    button->setAutoDefault(false);
    layout->addWidget(button);
    QObject::connect(button, &QPushButton::clicked, button, std::move(task));
    return button;
}

QTreeWidget* table(QBoxLayout* layout, const QString& name, const QStringList& columns) {
    auto* tree = new QTreeWidget;
    tree->setObjectName(name);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setHeaderLabels(columns);
    tree->header()->setResizeContentsPrecision(0);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree->header()->setStretchLastSection(false);
    layout->addWidget(tree, 2);
    return tree;
}

QString phase(CaseOutcome value) {
    switch (value) {
    case CaseOutcome::Failed: return QDialog::tr("Failed");
    case CaseOutcome::Skipped: return QDialog::tr("Skipped");
    case CaseOutcome::Passed: return QDialog::tr("Passed");
    case CaseOutcome::Unknown: return QStringLiteral("—");
    }
    return {};
}

QString ordinal(int index) {
    return index < 0 ? QStringLiteral("—") : QString::number(index + 1);
}

class StepItem final : public QTreeWidgetItem {
public:
    explicit StepItem(const CaseStep& step) : step_(step) {}

    QVariant data(int column, int role) const override {
        if (role == Qt::ToolTipRole && column == kSequenceColumn) return Qt::convertFromPlainText(step_.node);
        if (role != Qt::DisplayRole && role != Qt::EditRole) return QTreeWidgetItem::data(column, role);
        switch (column) {
        case 0: return ordinal(step_.collected);
        case 1: return ordinal(step_.started);
        case 2: return ordinal(step_.finished);
        case kSequenceColumn: return step_.node;
        case 4: return QString::number(step_.occurrence);
        case 5: return phase(step_.setup);
        case 6: return phase(step_.call);
        case 7: return phase(step_.teardown);
        default: return {};
        }
    }

private:
    CaseStep step_;
};

QString title(const SequenceSample& sample) {
    return QStringLiteral("#%1 · %2 · %3").arg(sample.trial.session)
        .arg(sample.title, sample.trial.began.toLocalTime().toString(Qt::ISODate));
}

QString stepDescription(const StepEvidence& point) {
    QStringList lines;
    if (point.failureLine >= 0) lines << QDialog::tr("Failure at %1:%2").arg(point.failureFile).arg(point.failureLine + 1);
    const auto& fields = point.conditions;
    if (!fields.pythonVersion.isEmpty()) lines << QStringLiteral("Python ") + fields.pythonVersion;
    if (!fields.fixtures.isEmpty()) lines << QDialog::tr("Fixtures") + u'\n' + fields.fixtures.join(u'\n');
    return lines.join(u'\n');
}

QStringList conditionChanges(const StepEvidence& a, const StepEvidence& b, const QString& previous, const QString& tree) {
    QStringList differences;
    const auto check = [&](const QString& name, const QString& left, const QString& right) {
        if (left.isEmpty() || right.isEmpty()) differences << name + QStringLiteral(" · ") + QDialog::tr("Unknown");
        else if (left != right) differences << name + QStringLiteral(" · ") + QDialog::tr("Changed");
    };
    check(QDialog::tr("Version"), previous, tree);
    check(QDialog::tr("Interpreter"), a.conditions.pythonVersion, b.conditions.pythonVersion);
    check(QDialog::tr("Configuration"), a.conditions.configDigest, b.conditions.configDigest);
    check(QDialog::tr("Test"), a.conditions.testDigest, b.conditions.testDigest);
    check(QDialog::tr("Fixtures"), a.conditions.fixtureDigest, b.conditions.fixtureDigest);
    return differences.isEmpty() ? QStringList{QDialog::tr("Same test conditions")} : differences;
}

QStringList changes(const SequenceSample& before, const SequenceSample& after, int target) {
    const auto& a = before.trial;
    const auto& b = after.trial;
    const auto step = b.sequence.steps.value(target);
    const auto& previous = a.sequence.steps;
    const auto found = std::find_if(previous.cbegin(), previous.cend(), [&](const auto& it) {
        return it.node == step.node && it.occurrence == step.occurrence;
    });
    if (found == previous.cend()) return {QDialog::tr("No matching occurrence")};
    const int index = static_cast<int>(found - previous.cbegin());
    const auto diff = compareSequences(a.sequence, b.sequence, index, target);
    QStringList lines{title(before) + QStringLiteral(" → ") + title(after)};
    lines << conditionChanges(a.evidence.value(index), b.evidence.value(target), a.tree, b.tree);
    if (!diff.comparable) lines << QDialog::tr("Insufficient evidence");
    if (diff.firstDivergence >= 0) lines << QDialog::tr("First difference at step %1").arg(diff.firstDivergence + 1);
    if (diff.stage != CaseStage::None) lines << stageName(diff.stage);
    const auto append = [&](const QString& label, const QList<int>& indices, const CaseSequence& order) {
        if (indices.isEmpty()) return;
        QStringList names;
        for (int n : indices) names << order.steps.at(n).node;
        lines << label + QStringLiteral(" · ") + names.join(QStringLiteral(", "));
    };
    append(QDialog::tr("Added"), diff.added, b.sequence);
    append(QDialog::tr("Missing"), diff.missing, a.sequence);
    append(QDialog::tr("Moved"), diff.moved, b.sequence);
    return lines;
}

}  // namespace

CaseSequenceDialog::CaseSequenceDialog(QWidget* parent, SequenceRuns* runs, const SequenceSample& source, int reportIndex)
    : QDialog(parent), runs_(runs), tabs_(new QTabWidget), status_(new QLabel) {
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("sequenceDialog");
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    auto* layout = new QVBoxLayout(this);
    status_->setTextFormat(Qt::PlainText);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    status_->setWordWrap(true);
    status_->setObjectName("sequenceStatus");
    layout->addWidget(status_);
    tabs_->setObjectName("sequenceTabs");
    layout->addWidget(tabs_, 1);
    addReport();
    addPlan();
    addHistory();
    addControls();
    load(source, reportIndex);
    refreshHistory();
    connect(runs_, &SequenceRuns::started, this, &CaseSequenceDialog::preview);
    connect(runs_, &SequenceRuns::fullSettled, this, [this](int, bool passed) {
        if (!passed) message(tr("Full configuration did not pass."));
    }, Qt::QueuedConnection);
    connect(runs_, &SequenceRuns::changed, this, &CaseSequenceDialog::refresh);
    connect(runs_, &SequenceRuns::settled, this, [this](int) {
        tabs_->setCurrentWidget(history_->parentWidget());
        history_->setCurrentItem(nullptr);
    });
}

TestConsole* CaseSequenceDialog::sourceConsole() const {
    return source_.console;
}

void CaseSequenceDialog::useTrial(const SequenceSample& trial) {
    load(trial);
    selectTrial(trial.trial.session);
    tabs_->setCurrentWidget(order_->parentWidget());
}

void CaseSequenceDialog::selectTrial(int session) {
    for (int i = 0; i < history_->topLevelItemCount(); ++i) {
        auto* item = history_->topLevelItem(i);
        if (item->data(0, kId).toInt() != session) continue;
        history_->setCurrentItem(item);
        history_->scrollToItem(item);
        break;
    }
}

void CaseSequenceDialog::message(const QString& text) {
    constexpr int kMaxSummary = 180;
    status_->setText(text.size() <= kMaxSummary ? text : text.left(kMaxSummary) + QStringLiteral("…"));
    status_->setToolTip(Qt::convertFromPlainText(text));
}

void CaseSequenceDialog::addReport() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* top = new QHBoxLayout;
    layout->addLayout(top);
    top->addWidget(new QLabel(tr("Compare with")));
    comparison_ = new QComboBox;
    comparison_->setObjectName("sequenceCompare");
    comparison_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    top->addWidget(comparison_, 1);
    connect(comparison_, &QComboBox::currentIndexChanged, this, &CaseSequenceDialog::inspect);
    steps_ = table(layout, "sequenceSteps", {tr("Collected"), tr("Started"), tr("Finished"), tr("Node ID"),
                   tr("Occurrence"), tr("Setup"), tr("Test body"), tr("Teardown")});
    steps_->header()->setSectionResizeMode(kSequenceColumn, QHeaderView::Stretch);
    connect(steps_, &QTreeWidget::currentItemChanged, this, &CaseSequenceDialog::inspect);
    auto* bar = new QHBoxLayout;
    layout->addLayout(bar);
    action(bar, tr("Use as target"), "sequenceTarget", [this] {
        const int row = steps_->indexOfTopLevelItem(steps_->currentItem());
        if (link_.present() && source_.trial.sequence.steps.value(row).node != link_.local.nodes.value(link_.local.target))
            link_ = {};
        setTarget(row);
        tabs_->setCurrentWidget(order_->parentWidget());
    });
    action(bar, tr("Go to Source"), "sequenceSource", [this] { openLocation(false); });
    action(bar, tr("Fixtures"), "sequenceFixtures", [this] { openLocation(true); });
    action(bar, tr("Show report"), "sequenceResult", [this] {
        const int row = steps_->indexOfTopLevelItem(steps_->currentItem());
        runs_->showResult(source_, source_.trial.sequence.steps.value(row).reportIndex);
    });
    details_ = pane(layout, "sequenceDetails");
    tabs_->addTab(page, tr("Execution order"));
}

void CaseSequenceDialog::addPlan() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(new QLabel(tr("Check prerequisites to keep when shortening the list.")));
    order_ = new QListWidget;
    order_->setObjectName("sequencePlan");
    order_->setDragDropMode(QAbstractItemView::InternalMove);
    layout->addWidget(order_, 2);
    connect(order_->model(), &QAbstractItemModel::rowsMoved, this, &CaseSequenceDialog::preview);
    connect(order_, &QListWidget::itemChanged, this, &CaseSequenceDialog::preview);
    auto* edit = new QHBoxLayout;
    layout->addLayout(edit);
    action(edit, tr("Add prerequisite…"), "sequenceAdd", [this] { insertPrerequisite(); });
    action(edit, tr("Move Up"), "sequenceUp", [this] { move(-1); });
    action(edit, tr("Move Down"), "sequenceDown", [this] { move(1); });
    action(edit, tr("Remove"), "sequenceDrop", [this] {
        if (!order_->currentItem() || order_->currentItem()->data(kTarget).toBool()) return;
        delete order_->takeItem(order_->currentRow());
        preview();
    });
    action(edit, tr("Reset"), "sequenceReset", [this] { editPlan(initial_); });
    auto* half = new QHBoxLayout;
    layout->addLayout(half);
    action(half, tr("Debug sequence…"), "sequenceDebug", [this] { runs_->debug(source_, request()); });
    action(half, tr("Omit first half"), "sequenceFirstHalf", [this] { reduce(true); });
    action(half, tr("Omit second half"), "sequenceSecondHalf", [this] { reduce(false); });
    preview_ = pane(layout, "sequencePreview");
    tabs_->addTab(page, tr("Prepare trial"));
}

void CaseSequenceDialog::addHistory() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    history_ = table(layout, "sequenceTrials", {tr("Run"), tr("Result"), tr("Target"), tr("Steps")});
    history_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    connect(history_, &QTreeWidget::currentItemChanged, this, &CaseSequenceDialog::showTrial);
    auto* bar = new QHBoxLayout;
    layout->addLayout(bar);
    action(bar, tr("Use this trial"), "sequenceReuse", [this] {
        const auto sample = runs_->sample(selectedSession());
        if (sample.trial.session) load(sample);
    });
    action(bar, tr("Pin / unpin"), "sequencePin", [this] {
        if (selectedSession() && !runs_->pin(selectedSession())) message(tr("You can pin two trials."));
    });
    action(bar, tr("Remove"), "sequenceRemove", [this] { forget(false); });
    action(bar, tr("Clear list"), "sequenceClear", [this] { forget(true); });
    auto* shareBar = new QHBoxLayout;
    layout->addLayout(shareBar);
    action(shareBar, tr("Add to Handoff Draft"), "sequenceHandoff", [this] { share(); });
    action(shareBar, tr("Export sequence…"), "sequenceExport", [this] { exportTrials(); });
    action(shareBar, tr("Open sequence…"), "sequenceImport", [this] { importTrial(); });
    auto* verify = new QHBoxLayout;
    layout->addLayout(verify);
    action(verify, tr("Run full configuration…"), "sequenceFull", [this] { verifyAll(); });
    counterexample_ = action(verify, tr("View counterexample"), "sequenceCounterexample", [this] {
        selectTrial(runs_->sample(selectedSession()).counterexample);
        history_->setFocus();
    });
    observation_ = pane(layout, "sequenceObservation");
    tabs_->addTab(page, tr("Trials"));
}

void CaseSequenceDialog::addControls() {
    auto* controls = new QHBoxLayout;
    static_cast<QVBoxLayout*>(layout())->addLayout(controls);
    mode_ = new QComboBox;
    mode_->setObjectName("sequenceMode");
    mode_->addItems({tr("Target only"), tr("In the listed order"), tr("Target first")});
    mode_->setCurrentIndex(1);
    connect(mode_, &QComboBox::currentIndexChanged, this, &CaseSequenceDialog::preview);
    controls->addWidget(mode_, 1);
    run_ = action(controls, tr("Run trial"), "sequenceRun", [this] { run(); });
    stop_ = action(controls, tr("Stop"), "sequenceStop", [this] { runs_->stop(); });
    action(controls, tr("Close"), "sequenceClose", [this] { close(); });
}

void CaseSequenceDialog::load(const SequenceSample& sample, int reportIndex) {
    source_ = sample;
    const auto& trial = source_.trial;
    const auto& sequence = trial.sequence;
    setWindowTitle(tr("Compare execution order…") + QStringLiteral(" · ") + title(source_));
    int index = -1;
    {
        const QSignalBlocker guard(steps_);
        steps_->clear();
        QList<QTreeWidgetItem*> items;
        items.reserve(sequence.steps.size());
        for (int i = 0; i < sequence.steps.size(); ++i) {
            const auto& step = sequence.steps.at(i);
            items.append(new StepItem(step));
            if ((reportIndex >= 0 && step.reportIndex == reportIndex)
                || (reportIndex < 0 && index < 0 && step.failureStage() != CaseStage::None)) index = i;
        }
        steps_->addTopLevelItems(items);
        if (reportIndex < 0 && trial.plan.valid()) index = trial.targetStep();
        if (reportIndex < 0 && index < 0 && !sequence.steps.isEmpty()) index = static_cast<int>(sequence.steps.size()) - 1;
        steps_->setCurrentItem(steps_->topLevelItem(index));
    }
    link_ = sample.link;
    setTarget(index);
    if (reportIndex < 0 && trial.plan.valid()) editPlan(initial_ = trial.plan);
    refreshComparisons();
    tabs_->setCurrentIndex(0);
}

void CaseSequenceDialog::refresh() {
    refreshHistory();
    refreshComparisons();
    preview();
}

void CaseSequenceDialog::refreshHistory() {
    const int selected = selectedSession();
    {
        const QSignalBlocker block(history_);
        history_->clear();
        for (const auto& sample : runs_->history()) {
            const auto& trial = sample.trial;
            const QString pin = sample.pinned ? QStringLiteral("★ ") : QString();
            auto* row = new QTreeWidgetItem(history_, {pin + QString::number(trial.session), trialStatusText(trial.status()),
                trial.plan.nodes.value(trial.plan.target), QString::number(trial.plan.nodes.size())});
            row->setData(0, kId, trial.session);
            row->setToolTip(0, Qt::convertFromPlainText(title(sample)));
            if (selected == trial.session) history_->setCurrentItem(row);
        }
        if (!history_->currentItem()) history_->setCurrentItem(history_->topLevelItem(0));
    }
    showTrial();
}

void CaseSequenceDialog::refreshComparisons() {
    const auto old = comparison_->currentData();
    {
        const QSignalBlocker guard(comparison_);
        comparison_->clear();
        comparison_->addItem(tr("Select a local run"), 0);
        comparisons_.clear();
        const auto add = [&](const SequenceSample& sample) {
            const auto id = sample.trial.session;
            if (source_.trial.session == id || comparisons_.contains(id)) return;
            comparisons_.insert(id, sample);
            comparison_->addItem(title(sample), id);
        };
        for (const auto& sample : runs_->history()) add(sample);
        const auto reports = runs_->reports();
        for (const auto& sample : reports) add(sample);
        comparison_->setCurrentIndex(qMax(0, comparison_->findData(old)));
    }
    inspect();
}

void CaseSequenceDialog::inspect() {
    const int row = steps_->indexOfTopLevelItem(steps_->currentItem());
    const auto& trial = source_.trial;
    QStringList lines;
    if (!trial.sequence.complete()) {
        lines << sequenceIssueText(trial.sequence.issue);
        if (trial.sequence.issueIndex >= 0) lines << tr("Step %1").arg(trial.sequence.issueIndex + 1);
    }
    if (row >= 0 && row < trial.sequence.steps.size()) {
        const auto& step = trial.sequence.steps.at(row);
        lines << step.node << stepDescription(trial.evidence.value(row));
        const auto other = comparisons_.constFind(comparison_->currentData().toInt());
        if (other != comparisons_.cend()) lines << changes(*other, source_, row);
    }
    lines.removeAll(QString());
    details_->setPlainText(lines.join(u'\n'));
}

void CaseSequenceDialog::openLocation(bool fixture) {
    const int row = steps_->indexOfTopLevelItem(steps_->currentItem());
    const auto& trial = source_.trial;
    if (row < 0 || row >= trial.evidence.size()) return;
    const auto& evidence = trial.evidence.at(row);
    if (fixture) {
        const auto files = evidence.conditions.fixtures;
        if (files.isEmpty()) return message(tr("No local fixtures"));
        const auto path = QInputDialog::getItem(this, tr("Fixtures"), tr("Go to Source"), files, 0, false);
        if (!path.isEmpty()) runs_->locate(source_, path, 0);
        return;
    }
    runs_->locate(source_, trial.sequence.steps.at(row).node.section("::", 0, 0), evidence.line);
}

void CaseSequenceDialog::setTarget(int index) {
    target_ = index;
    const auto& steps = source_.trial.sequence.steps;
    SequencePlan plan;
    if (index >= 0 && index < steps.size()) {
        const int begin = qMax(0, index + 1 - SequencePlan::kLimit);
        for (int i = begin; i <= index; ++i) plan.nodes << steps.at(i).node;
        plan.target = index - begin;
    }
    editPlan(initial_ = plan);
}

void CaseSequenceDialog::insertPrerequisite() {
    auto plan = edited();
    if (!plan.valid()) return message(tr("Choose a target from a local pytest report."));
    if (plan.nodes.size() >= SequencePlan::kLimit) return message(tr("A trial can contain at most 50 steps."));
    QStringList names;
    for (const auto& item : source_.trial.sequence.steps) {
        if (item.reportIndex >= 0 && validTestNode(item.node)) names.append(item.node);
    }
    names.removeDuplicates();
    const auto choice = QInputDialog::getItem(this, tr("Add prerequisite…"), tr("Test"), names, 0, false);
    if (choice.isEmpty() || !names.contains(choice)) return;
    QSet<int> required;
    for (int index : std::as_const(plan.required)) required.insert(index < plan.target ? index : index + 1);
    plan.required = required;
    plan.nodes.insert(plan.target, choice);
    ++plan.target;
    editPlan(plan);
}

void CaseSequenceDialog::editPlan(const SequencePlan& plan) {
    const QSignalBlocker block(order_);
    order_->clear();
    const auto& trial = source_.trial;
    for (int i = 0; i < plan.nodes.size(); ++i) {
        const auto& node = plan.nodes.at(i);
        auto* row = new QListWidgetItem((i == plan.target ? tr("Target") + QStringLiteral(" · ") : QString()) + node, order_);
        row->setData(kId, node);
        row->setData(kTarget, i == plan.target);
        for (int j = 0; j < trial.sequence.steps.size(); ++j) {
            if (trial.sequence.steps.at(j).node == node) {
                row->setData(kSeconds, trial.evidence.value(j).seconds);
                break;
            }
        }
        if (i != plan.target) row->setCheckState(plan.required.contains(i) ? Qt::Checked : Qt::Unchecked);
    }
    order_->setCurrentRow(plan.target);
    mode_->setCurrentIndex(1);
    preview();
}

SequencePlan CaseSequenceDialog::edited() const {
    SequencePlan plan;
    for (int i = 0; i < order_->count(); ++i) {
        const auto* item = order_->item(i);
        if (item->data(kTarget).toBool()) plan.target = i;
        if (item->checkState() == Qt::Checked) plan.required.insert(i);
        plan.nodes << item->data(kId).toString();
    }
    return plan;
}

SequencePlan CaseSequenceDialog::request() const {
    auto plan = edited();
    if (mode_->currentIndex() == 0) return plan.single();
    if (mode_->currentIndex() == 2) return plan.targetFirst();
    return plan;
}

void CaseSequenceDialog::move(int offset) {
    const int row = order_->currentRow();
    if (row < 0 || row + offset < 0 || row + offset >= order_->count()) return;
    order_->insertItem(row + offset, order_->takeItem(row));
    order_->setCurrentRow(row + offset);
    preview();
}

void CaseSequenceDialog::reduce(bool first) {
    const auto plan = edited();
    auto smaller = plan.reduce(first);
    if (smaller.sameRequest(plan)) return message(tr("No more optional prerequisites to remove."));
    double seconds = 0;
    int saved = 0;
    int optional = 0;
    for (int i = 0; i < plan.target; ++i) {
        if (!plan.required.contains(i)) ++optional;
    }
    for (int i = 0; i < plan.target; ++i) {
        if (plan.required.contains(i)) continue;
        if ((saved++ < (optional + 1) / 2) == first) seconds += order_->item(i)->data(kSeconds).toDouble();
    }
    const auto summary = tr("Omit %1 cases (previously %2 s)?").arg(plan.nodes.size() - smaller.nodes.size()).arg(seconds, 0, 'f', 2);
    auto* layout = new QHBoxLayout;
    const auto column = [layout](const QStringList& steps) {
        auto* view = new QPlainTextEdit(steps.join(u'\n'));
        view->setReadOnly(true);
        view->setLineWrapMode(QPlainTextEdit::NoWrap);
        layout->addWidget(view);
    };
    column(plan.nodes);
    layout->addWidget(new QLabel(QStringLiteral("→")));
    column(smaller.nodes);
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Prepare trial"));
    auto* content = new QVBoxLayout(&dialog);
    content->addWidget(new QLabel(summary));
    content->addLayout(layout);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    content->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) editPlan(smaller);
}

void CaseSequenceDialog::preview() {
    const auto plan = request();
    const bool enabled = !runs_->busy() && runs_->available(source_) && source_.contains(plan);
    run_->setEnabled(enabled);
    stop_->setEnabled(runs_->busy());
    QStringList lines;
    for (int i = 0; i < plan.nodes.size(); ++i) {
        lines << ordinal(i) + (i == plan.target ? QStringLiteral(" → ") : QStringLiteral(" · ")) + plan.nodes.at(i);
    }
    const auto console = source_.console;
    if (console && runs_->available(source_)) lines << runs_->options(source_);
    if (link_.present()) lines << link_.label() << tr("Requested") << link_.requested.nodes.join(QStringLiteral(" → "));
    preview_->setPlainText(lines.join(u'\n'));
    if (runs_->busy()) return message(tr("Running…"));
    if (!runs_->available(source_)) return message(tr("Original test session closed or unavailable"));
    if (!plan.valid()) return message(tr("Choose a target from a local pytest report."));
    if (!enabled) return message(tr("Local rerun required"));
    QString summary = tr("%1 steps · Target %2").arg(plan.nodes.size()).arg(plan.nodes.at(plan.target));
    if (target_ >= SequencePlan::kLimit) summary += QStringLiteral(" · ") + tr("Only the last 50 steps are preselected.");
    if (link_.variant(plan)) summary.prepend(tr("Local variant") + QStringLiteral(" · "));
    message(summary);
}

void CaseSequenceDialog::run() {
    if (!runs_->run(source_, request(), link_)) message(tr("Save your changes and check the local test selection."));
}

int CaseSequenceDialog::selectedSession() const {
    const auto* item = history_->currentItem();
    return item ? item->data(0, kId).toInt() : 0;
}

void CaseSequenceDialog::showTrial() {
    const auto sample = runs_->sample(selectedSession());
    const auto& trial = sample.trial;
    const auto example = runs_->sample(sample.counterexample);
    counterexample_->setVisible(sample.counterexample != 0);
    counterexample_->setEnabled(example.trial.session != 0);
    if (!trial.session) return observation_->clear();
    const auto state = trial.status();
    QStringList lines{title(sample), trialStatusText(state)};
    if (sample.counterexample) lines << describeCounterexample(sample.counterexample, &example.trial);
    if (trial.variant) lines << tr("Local variant");
    if (sample.link.present()) {
        lines << sample.link.label() << tr("Original") << sample.link.requested.nodes.join(QStringLiteral(" → "));
        lines << tr("Local") << sample.link.mapped.nodes.join(QStringLiteral(" → "));
    }
    if (!trial.tree.isEmpty()) lines << tr("Version") + QStringLiteral(" · ") + trial.tree;
    if (sample.fullSession) lines << tr("Full configuration") + QStringLiteral(" · #%1 · %2").arg(sample.fullSession).arg(sample.fullTree);
    if (!runs_->available(sample)) lines << tr("Original test session closed or unavailable");
    if (!trial.sequence.complete()) lines << sequenceIssueText(trial.sequence.issue);
    lines << tr("Requested") << trial.plan.nodes.join(QStringLiteral(" → ")) << tr("Observed");
    for (int i = 0; i < trial.sequence.steps.size(); ++i) {
        const auto& step = trial.sequence.steps.at(i);
        QString text = ordinal(step.started) + QStringLiteral(" · ") + step.node + QStringLiteral(" · ") + phase(step.call);
        if (step.failureStage() != CaseStage::None) {
            const auto evidence = trial.evidence.value(i);
            text += QStringLiteral(" · ") + stageName(step.failureStage());
            if (evidence.failureLine >= 0) text += QStringLiteral(" · %1:%2").arg(evidence.failureFile).arg(evidence.failureLine + 1);
        }
        lines << text;
    }
    int passed = 0, failed = 0, unknown = 0;
    const auto* baseline = trial.status() == TrialStatus::FailedTarget
        ? (trial.sameFailure(trial) ? &sample : nullptr) : failureBaseline(sample);
    const auto* shortest = baseline;
    for (const auto& other : runs_->history()) {
        const bool same = other.trial.plan.sameRequest(trial.plan);
        const bool reproduced = baseline && baseline->trial.sameFailure(other.trial);
        if (reproduced && other.trial.plan.nodes.size() < shortest->trial.plan.nodes.size()
            && other.trial.plan.reductionOf(trial.plan)) shortest = &other;
        if (!same) continue;
        if (!trial.comparable(other.trial)) ++unknown;
        else if (other.trial.status() == TrialStatus::Passed) ++passed;
        else if (reproduced) ++failed;
        else ++unknown;
    }
    lines.prepend(tr("Same failure %1 · Passed %2 · Inconclusive %3").arg(failed).arg(passed).arg(unknown));
    if (shortest) lines.prepend(tr("Shortest observed reproduction · #%1").arg(shortest->trial.session));
    observation_->setPlainText(lines.join(u'\n'));
}

const SequenceSample* CaseSequenceDialog::failureBaseline(const SequenceSample& sample) const {
    const SequenceSample* recent = nullptr;
    for (const auto& item : runs_->history()) {
        if (!item.trial.plan.sameRequest(sample.trial.plan) || !item.trial.comparable(sample.trial)
            || !item.trial.sameFailure(item.trial)) continue;
        if (item.pinned) return &item;
        if (!recent) recent = &item;
    }
    return recent;
}

void CaseSequenceDialog::forget(bool all) {
    const int session = selectedSession();
    if (!all && !session) return;
    QList<int> selected;
    for (const auto& item : runs_->history()) {
        if (all || item.trial.session == session) selected.append(item.trial.session);
    }
    const QString warning = tr("Remove the selected observations? Linked drafts and requirements will need new evidence.");
    QMessageBox prompt(QMessageBox::Question, all ? tr("Clear list") : tr("Remove"), warning,
                       QMessageBox::Yes | QMessageBox::Cancel, this);
    prompt.setDefaultButton(QMessageBox::Cancel);
    const auto refs = runs_->references(all ? 0 : session);
    if (!refs.isEmpty()) prompt.setInformativeText(refs.join(u'\n'));
    prompt.setTextFormat(Qt::PlainText);
    connect(this, &QDialog::finished, &prompt, &QDialog::reject);
    if (prompt.exec() == QMessageBox::Yes) {
        for (const auto id : selected) runs_->remove(id);
    }
}

void CaseSequenceDialog::verifyAll() {
    const auto sample = runs_->sample(selectedSession());
    if (!runs_->available(sample) || runs_->busy()) return message(tr("Local rerun required"));
    QMessageBox ask(QMessageBox::Question, tr("Run full configuration…"), title(sample), QMessageBox::Ok | QMessageBox::Cancel, this);
    ask.setInformativeText(tr("Run the original configuration with all its arguments?"));
    ask.setTextFormat(Qt::PlainText);
    ask.setDefaultButton(QMessageBox::Cancel);
    connect(this, &QDialog::finished, &ask, &QDialog::reject);
    if (ask.exec() == QMessageBox::Ok && !runs_->runFull(sample)) message(tr("Local rerun required"));
}

void CaseSequenceDialog::share() {
    const auto sample = runs_->sample(selectedSession());
    if (!runs_->available(sample) || sample.trial.tree.isEmpty()) return message(tr("Local rerun required"));
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Add to Handoff Draft"));
    dialog.resize(scaled(650), scaled(430));
    auto* layout = new QVBoxLayout(&dialog);
    auto* request = new QCheckBox(tr("Requested order"));
    request->setObjectName("sequenceIncludeRequest");
    request->setChecked(true);
    auto* target = new QCheckBox(tr("Target"));
    target->setChecked(true);
    auto* include = new QCheckBox(tr("Include node IDs and their parameter values"));
    include->setObjectName("sequenceIncludeNodes");
    auto* observed = new QCheckBox(tr("Include observed outcome and execution order"));
    auto* expected = new QLineEdit;
    expected->setPlaceholderText(tr("Expected"));
    expected->setMaxLength(1024);
    for (auto* field : {request, target, include, observed}) layout->addWidget(field);
    layout->addWidget(expected);
    auto* split = new QCheckBox(tr("Prepare separate assignments for investigation and regression tests"));
    split->setObjectName("sequenceSplit");
    layout->addWidget(split);
    auto* text = pane(layout, "sequenceDraftPreview");
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    const auto update = [=, &sample, this] {
        text->setPlainText(runs_->summary(sample, include->isChecked(), observed->isChecked(), expected->text(),
                                         request->isChecked(), target->isChecked()));
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!text->toPlainText().isEmpty());
    };
    for (auto* field : {request, target, include, observed}) connect(field, &QCheckBox::toggled, &dialog, update);
    connect(expected, &QLineEdit::textChanged, &dialog, update);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    update();
    if (dialog.exec() == QDialog::Accepted && runs_->current(sample.trial.session, sample.trial.tree)
        && !text->toPlainText().isEmpty()) {
        emit runs_->draftRequested(sample.trial.session, text->toPlainText(), split->isChecked());
    }
}

}  // namespace je
