#include "ui/WorkflowStepForm.h"

#include "core/WorkflowImport.h"
#include "ui/WorkflowWidgets.h"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace je::workflowUi {
namespace {

enum Kind { Manual, Handoff, Check };
using Mode = WorkflowCheck::Mode;

constexpr int kLines = 94;
constexpr int kRules = 148;

QPlainTextEdit* lines(const QString& name, const QString& label) {
    auto* field = new QPlainTextEdit;
    field->setObjectName(name);
    field->setAccessibleName(label);
    field->setTabChangesFocus(true);
    field->setFixedHeight(scaled(kLines));
    return field;
}

QComboBox* menu(const QString& name, const QString& label) {
    auto* box = new QComboBox;
    box->setObjectName(name);
    box->setAccessibleName(label);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    return box;
}

QStringList dependencies(const QString& text) {
    static const QRegularExpression separator(QStringLiteral(R"([,\s]+)"));
    return text.split(separator, Qt::SkipEmptyParts);
}

QFormLayout* form(QWidget* page) {
    auto* fields = new QFormLayout(page);
    fields->setContentsMargins(0, 0, 0, 0);
    fields->setRowWrapPolicy(QFormLayout::WrapLongRows);
    fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return fields;
}

}  // namespace

StepForm::StepForm(const QString& project) : project_(project) {
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(common());
    layout->addWidget(handoff_ = handoff());
    layout->addWidget(check_ = check());
    layout->addStretch();
    for (auto* combo : {type_, role_, mode_}) {
        connect(combo, &QComboBox::currentIndexChanged, this, [this] {
            visibility();
            emit edited();
        });
    }
    for (auto* field : {slot_, needs_}) connect(field, &QLineEdit::textChanged, this, &StepForm::edited);
    for (auto* field : {goal_, scope_, order_}) connect(field, &QPlainTextEdit::textChanged, this, &StepForm::edited);
    connect(target_, &QSpinBox::valueChanged, this, &StepForm::edited);
    connect(criteria_, &QTableWidget::cellChanged, this, &StepForm::edited);
    connect(id_, &QLineEdit::editingFinished, this, [this] { emit renameRequested(id_->text()); });
    connect(addNeed_, &QComboBox::activated, this, &StepForm::addPrerequisite);
    visibility();
}

QWidget* StepForm::common() {
    auto* page = new QWidget;
    auto* fields = form(page);
    id_ = line("workflowStepId", tr("Step ID"));
    fields->addRow(tr("Step ID"), id_);
    type_ = menu("workflowStepKind", tr("Step type"));
    type_->addItem(tr("Manual"), Manual);
    type_->addItem(tr("Handoff"), Handoff);
    type_->addItem(tr("Local check"), Check);
    fields->addRow(tr("Step type"), type_);
    goal_ = lines("workflowGoal", tr("Goal"));
    goal_->setPlaceholderText(tr("Describe one task. Use {{input.id}} to include an input."));
    fields->addRow(tr("Goal"), goal_);
    needs_ = line("workflowNeeds", tr("Prerequisites"));
    needs_->setPlaceholderText(tr("Step IDs separated by commas"));
    fields->addRow(tr("Prerequisites"), needs_);
    addNeed_ = menu("workflowChooseNeed", tr("Add or remove a prerequisite"));
    fields->addRow(QString(), addNeed_);
    return page;
}

QWidget* StepForm::handoff() {
    auto* page = new QWidget;
    auto* fields = form(page);
    role_ = menu("workflowRole", tr("Role"));
    role_->addItem(tr("Fix"), static_cast<int>(PartRole::Fix));
    role_->addItem(tr("Test"), static_cast<int>(PartRole::Test));
    role_->addItem(tr("Review · read only"), static_cast<int>(PartRole::Review));
    fields->addRow(tr("Role"), role_);
    scope_ = lines("workflowScope", tr("Scope"));
    scope_->setPlaceholderText(QStringLiteral("src/\n!src/config.py"));
    fields->addRow(tr("Scope"), scope_);
    fields->addRow(note(tr("One project path per line. End folders with / and prefix protected paths with !.")));
    auto* paths = new QHBoxLayout;
    auto* file = action(tr("Add file…"), "workflowScopeFile");
    auto* folder = action(tr("Add folder…"), "workflowScopeFolder");
    paths->addWidget(file);
    paths->addWidget(folder);
    paths->addStretch();
    fields->addRow(paths);
    connect(file, &QPushButton::clicked, this, [this] { choosePath(false); });
    connect(folder, &QPushButton::clicked, this, [this] { choosePath(true); });
    criteria_ = pairs("workflowCriteria", tr("Acceptance criteria"));
    criteria_->setFixedHeight(scaled(kRules));
    fields->addRow(criteria_);
    auto* rules = new QHBoxLayout;
    auto* add = action(tr("Add criterion"), "workflowAddCriterion");
    auto* remove = action(tr("Remove"), "workflowRemoveCriterion");
    rules->addWidget(add);
    rules->addWidget(remove);
    rules->addStretch();
    fields->addRow(rules);
    connect(add, &QPushButton::clicked, this, &StepForm::addCriterion);
    connect(remove, &QPushButton::clicked, this, [this] {
        if (criteria_->currentRow() < 0) return;
        criteria_->removeRow(criteria_->currentRow());
        emit edited();
    });
    return page;
}

QWidget* StepForm::check() {
    auto* page = new QWidget;
    auto* fields = form(page);
    slot_ = line("workflowSlot", tr("Configuration slot"));
    fields->addRow(tr("Configuration slot"), slot_);
    fields->addRow(note(tr("Use a slot ID. Choose the program and arguments locally when starting the workflow.")));
    mode_ = menu("workflowMode", tr("Required evidence"));
    mode_->addItem(tr("Local command · exit code zero"), static_cast<int>(Mode::Local));
    mode_->addItem(tr("Full test run"), static_cast<int>(Mode::Full));
    mode_->addItem(tr("Ordered pytest run and full test run"), static_cast<int>(Mode::Ordered));
    fields->addRow(tr("Required evidence"), mode_);
    ordered_ = new QWidget;
    auto* sequence = form(ordered_);
    order_ = lines("workflowOrder", tr("Pytest order"));
    order_->setPlaceholderText(QStringLiteral("tests/test_cart.py::test_currency\ntests/test_cart.py::test_refund"));
    sequence->addRow(tr("Pytest order"), order_);
    sequence->addRow(note(tr("One full node per line. Repeated nodes keep their positions.")));
    target_ = new QSpinBox;
    target_->setObjectName("workflowTarget");
    target_->setRange(1, SequencePlan::kLimit);
    target_->setAccessibleName(tr("Target position"));
    sequence->addRow(tr("Target position"), target_);
    fields->addRow(ordered_);
    return page;
}

void StepForm::visibility() {
    handoff_->setVisible(type_->currentData().toInt() == Handoff);
    check_->setVisible(type_->currentData().toInt() == Check);
    ordered_->setVisible(mode_->currentData().toInt() == static_cast<int>(Mode::Ordered));
}

void StepForm::choosePath(bool folder) {
    const auto path = folder ? QFileDialog::getExistingDirectory(this, tr("Add folder…"), project_)
                             : QFileDialog::getOpenFileName(this, tr("Add file…"), project_);
    if (!path.isEmpty()) scope_->appendPlainText(QDir(project_).relativeFilePath(path) + (folder ? "/" : ""));
}

void StepForm::addCriterion() {
    if (criteria_->rowCount() >= WorkflowLimits::kCriteria) return;
    QSet<QString> used;
    for (int i = 0; i < criteria_->rowCount(); ++i) used.insert(criteria_->item(i, 0)->text());
    {
        const QSignalBlocker guard(criteria_);
        appendPair(criteria_, workflowStepId("criterion", used), {});
    }
    const int row = criteria_->rowCount() - 1;
    criteria_->setCurrentCell(row, 1);
    criteria_->editItem(criteria_->item(row, 1));
    emit edited();
}

void StepForm::addPrerequisite(int index) {
    if (index <= 0) return;
    auto ids = dependencies(needs_->text());
    const auto id = addNeed_->itemData(index).toString();
    if (!ids.removeAll(id)) ids.append(id);
    needs_->setText(ids.join(", "));
    addNeed_->setCurrentIndex(0);
}

void StepForm::prerequisites(const WorkflowDefinition& plan, int index) {
    addNeed_->clear();
    addNeed_->addItem(tr("Add or remove a prerequisite"));
    for (int i = 0; i < plan.steps.size(); ++i) {
        if (i == index) continue;
        const auto& other = plan.steps.at(i);
        addNeed_->addItem(other.id + QStringLiteral(" · ") + other.goal, other.id);
    }
    addNeed_->setEnabled(addNeed_->count() > 1);
}

void StepForm::display(const WorkflowDefinition& plan, int index) {
    const QSignalBlocker guard(this);
    if (index < 0 || index >= plan.steps.size()) {
        setEnabled(false);
        id_->clear();
        goal_->clear();
        needs_->clear();
        addNeed_->clear();
        addNeed_->setEnabled(false);
        type_->setCurrentIndex(0);
        return;
    }
    setEnabled(true);
    const auto& step = plan.steps.at(index);
    id_->setText(step.id);
    type_->setCurrentIndex(step.handoff() ? Handoff : step.check() ? Check : Manual);
    goal_->setPlainText(step.goal);
    needs_->setText(step.needs.join(", "));
    prerequisites(plan, index);
    const auto* work = step.handoff();
    const auto* test = step.check();
    role_->setCurrentIndex(work ? role_->findData(static_cast<int>(work->role)) : 0);
    scope_->setPlainText(work ? work->scope.join(u'\n') : QString());
    criteria_->setRowCount(0);
    if (work) {
        for (const auto& rule : work->criteria) appendPair(criteria_, rule.id, rule.text);
    }
    slot_->setText(test ? test->slot : step.id);
    mode_->setCurrentIndex(test ? mode_->findData(static_cast<int>(test->mode)) : 0);
    order_->setPlainText(test ? test->order.nodes.join(u'\n') : QString());
    target_->setValue(test && test->order.target >= 0 ? test->order.target + 1 : 1);
    visibility();
}

void StepForm::applyTo(WorkflowStep& step) const {
    step.goal = goal_->document()->toRawText().replace(QChar::ParagraphSeparator, u'\n');
    step.needs = dependencies(needs_->text());
    if (type_->currentData().toInt() == Handoff) {
        WorkflowHandoff work;
        work.role = static_cast<PartRole>(role_->currentData().toInt());
        work.scope = scope_->document()->toRawText().split(QChar::ParagraphSeparator, Qt::SkipEmptyParts);
        for (int i = 0; i < criteria_->rowCount(); ++i) {
            work.criteria.append(WorkflowCriterion{criteria_->item(i, 0)->text(), criteria_->item(i, 1)->text()});
        }
        step.task = std::move(work);
    } else if (type_->currentData().toInt() == Check) {
        WorkflowCheck check;
        check.slot = slot_->text();
        check.mode = static_cast<Mode>(mode_->currentData().toInt());
        if (check.mode == Mode::Ordered) {
            check.order.nodes = order_->document()->toRawText().split(QChar::ParagraphSeparator, Qt::SkipEmptyParts);
            check.order.target = target_->value() - 1;
        }
        step.task = std::move(check);
    } else step.task = std::monostate{};
}

void StepForm::enterGoal() {
    goal_->setFocus();
    goal_->selectAll();
}

void StepForm::setId(const QString& id) {
    id_->setText(id);
}

}  // namespace je::workflowUi
