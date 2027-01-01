#include "ui/WorkflowEditor.h"

#include "core/WorkflowEdit.h"
#include "ui/WorkflowPicker.h"
#include "ui/WorkflowStepForm.h"
#include "ui/WorkflowWidgets.h"

#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace je {
namespace {

using namespace workflowUi;
constexpr int kWidth = 990;
constexpr int kHeight = 740;
constexpr int kIdWidth = 175;
constexpr int kEditDelay = 130;
constexpr int kMessageLines = 3;

QString kind(const WorkflowStep& step) {
    if (const auto* check = step.check()) {
        switch (check->mode) {
        case WorkflowCheck::Mode::Local: return StepForm::tr("Local check");
        case WorkflowCheck::Mode::Full: return StepForm::tr("Full test run");
        case WorkflowCheck::Mode::Ordered: return StepForm::tr("Ordered pytest run and full test run");
        }
    }
    if (const auto* work = step.handoff()) {
        if (work->role == PartRole::Review) return StepForm::tr("Review · read only");
        return work->role == PartRole::Test ? StepForm::tr("Test") : StepForm::tr("Fix");
    }
    return StepForm::tr("Manual");
}

QString describe(const WorkflowStep& step) {
    const auto headline = step.id + QStringLiteral(" · ") + kind(step);
    const auto waiting = step.needs.isEmpty() ? QString{} : QStringLiteral("\n← ") + step.needs.join(", ");
    return headline + u'\n' + step.goal + waiting;
}

QString overview(const WorkflowDefinition& plan, const WorkflowPreview& preview) {
    if (!preview.error.isEmpty()) return preview.error;
    QStringList lines;
    lines.append(StepForm::tr("Preview only. Final acceptance still requires your decision."));
    for (const auto& input : plan.inputs) lines.append(StepForm::tr("Input required · %1 · %2").arg(input.id, input.label));
    for (qsizetype i = 0; i < preview.stages.size(); ++i) {
        lines.append(StepForm::tr("Stage %1 · %2").arg(i + 1).arg(preview.stages.at(i).join(", ")));
        for (const auto& id : preview.stages.at(i)) {
            const auto& step = *plan.find(id);
            QString detail = "  " + id + " · " + kind(step);
            if (const auto* check = step.check()) detail += " · " + StepForm::tr("Choose a local configuration for %1").arg(check->slot);
            if (step.handoff()) detail += " · " + StepForm::tr("Choose a worktree and recipient or take over");
            if (!step.needs.isEmpty()) detail += " · " + StepForm::tr("Wait for %1").arg(step.needs.join(", "));
            lines.append(detail);
        }
    }
    if (!preview.missing.isEmpty()) lines.append(StepForm::tr("Missing or planned paths · %1").arg(preview.missing.join(", ")));
    lines.append("SHA-256 " + QString::fromLatin1(QCryptographicHash::hash(preview.json, QCryptographicHash::Sha256).toHex()));
    return lines.join(u'\n');
}

class Editor final : public QDialog {
public:
    Editor(QWidget* parent, const QString& project, const WorkflowDefinition& initial, const std::optional<PickedWorkflow>& imported);
    WorkflowDefinition plan() const { return plan_; }
    WorkflowImportNotes notes() const { return notes_; }
    std::optional<WorkflowDefinition> original() const { return original_; }

private:
    void heading(QVBoxLayout* layout);
    QWidget* stepList();
    QWidget* inputList();
    QWidget* previewPage();
    void footer(QVBoxLayout* layout);
    void load(int index);
    void resetList(int index);
    void select(int index);
    void filter();
    void editStep();
    void renameStep(const QString& id);
    void insertStep(WorkflowInsert how);
    void moveStep(int distance);
    void removeStep();
    void addInput();
    void removeInput();
    void editInput(int row, int column);
    void applyImport(const PickedWorkflow& batch);
    void undoImports();
    void changed();
    void summarize();
    void showPage();
    void proofread(bool finish);
    void completed(const WorkflowPreview& result, bool finish);
    void accept() override;
    bool eventFilter(QObject* watched, QEvent* event) override;

    QString project_;
    WorkflowDefinition plan_;
    std::optional<WorkflowDefinition> original_;
    std::optional<WorkflowDefinition> beforeImports_;
    WorkflowImportNotes notes_;
    QList<WorkflowSource> sources_;
    QStringList missing_;
    quint64 revision_ = 0;
    bool ready_ = false;
    QTimer idle_;
    QWidget* body_ = new QWidget;
    Panes* panes_ = nullptr;
    QWidget* detail_ = nullptr;
    QWidget* preview_ = nullptr;
    QLineEdit* id_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* search_ = nullptr;
    QListWidget* steps_ = nullptr;
    StepForm* step_ = nullptr;
    QTableWidget* inputs_ = nullptr;
    QPlainTextEdit* summary_ = nullptr;
    QPlainTextEdit* json_ = nullptr;
    QLabel* state_ = nullptr;
    QPushButton* undo_ = nullptr;
    QPushButton* up_ = nullptr;
    QPushButton* down_ = nullptr;
    QPushButton* duplicate_ = nullptr;
    QPushButton* split_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* next_ = nullptr;
};

Editor::Editor(QWidget* parent, const QString& project, const WorkflowDefinition& initial, const std::optional<PickedWorkflow>& imported)
    : QDialog(parent), project_(project), plan_(initial) {
    setObjectName("workflowEditor");
    setWindowTitle(tr("Workflow editor"));
    resize(scaled(kWidth), scaled(kHeight));
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(body_, 1);
    auto* page = new QVBoxLayout(body_);
    page->setContentsMargins(0, 0, 0, 0);
    heading(page);
    panes_ = new Panes(stepList(), tr("Steps"), "workflowEditorTabs");
    page->addWidget(panes_, 1);
    step_ = new StepForm(project_);
    detail_ = scrollable(step_);
    panes_->tabs()->addTab(detail_, tr("Step details"));
    panes_->tabs()->addTab(inputList(), tr("Inputs"));
    preview_ = previewPage();
    panes_->tabs()->addTab(preview_, tr("Preview and JSON"));
    footer(layout);
    idle_.setSingleShot(true);
    idle_.setInterval(kEditDelay);
    connect(&idle_, &QTimer::timeout, this, [this] {
        if (panes_->tabs()->currentWidget() == preview_) proofread(false);
        else summarize();
    });
    connect(panes_->tabs(), &QTabWidget::currentChanged, this, [this] { showPage(); });
    connect(steps_, &QListWidget::currentRowChanged, this, &Editor::select);
    connect(steps_, &QListWidget::itemActivated, this, [this] { panes_->tabs()->setCurrentWidget(detail_); });
    connect(step_, &StepForm::edited, this, &Editor::editStep);
    connect(step_, &StepForm::renameRequested, this, &Editor::renameStep);
    if (imported) applyImport(*imported);
    else load(0);
}

void Editor::heading(QVBoxLayout* layout) {
    auto* top = new QHBoxLayout;
    id_ = line("workflowId", tr("Workflow ID"));
    id_->setFixedWidth(scaled(kIdWidth));
    id_->setPlaceholderText(QStringLiteral("my-workflow"));
    name_ = line("workflowName", tr("Workflow name"));
    name_->setPlaceholderText(tr("Workflow name"));
    top->addWidget(new QLabel(tr("ID")));
    top->addWidget(id_);
    top->addWidget(name_, 1);
    layout->addLayout(top);
    connect(id_, &QLineEdit::textChanged, this, [this](const QString& value) {
        plan_.id = value;
        changed();
    });
    connect(name_, &QLineEdit::textChanged, this, [this](const QString& value) {
        plan_.name = value;
        changed();
    });
}

QWidget* Editor::stepList() {
    auto* page = new QWidget;
    auto* list = new QVBoxLayout(page);
    list->setContentsMargins(0, 0, 0, 0);
    auto* files = new QHBoxLayout;
    auto* open = action(tr("Add sources…"), "workflowAddSources");
    undo_ = action(tr("Undo imports"), "workflowUndoImports");
    files->addWidget(open);
    files->addWidget(undo_);
    list->addLayout(files);
    connect(open, &QPushButton::clicked, this, [this] {
        if (const auto result = pickSources(this, project_, plan_, sources_)) applyImport(*result);
    });
    connect(undo_, &QPushButton::clicked, this, &Editor::undoImports);
    search_ = line("workflowStepSearch", tr("Filter steps"));
    search_->setPlaceholderText(search_->accessibleName());
    search_->setClearButtonEnabled(true);
    list->addWidget(search_);
    connect(search_, &QLineEdit::textChanged, this, [this] { filter(); });
    steps_ = new QListWidget;
    steps_->setObjectName("workflowSteps");
    steps_->setAccessibleName(tr("Steps"));
    steps_->setAlternatingRowColors(true);
    steps_->setTextElideMode(Qt::ElideRight);
    list->addWidget(steps_, 1);
    auto* tools = new QHBoxLayout;
    auto* add = action(tr("Add step"), "workflowAddStep");
    duplicate_ = action(tr("Duplicate"), "workflowDuplicate");
    split_ = action(tr("Split"), "workflowSplit");
    for (auto* button : {add, duplicate_, split_}) tools->addWidget(button);
    list->addLayout(tools);
    connect(add, &QPushButton::clicked, this, [this] { insertStep(WorkflowInsert::Blank); });
    connect(duplicate_, &QPushButton::clicked, this, [this] { insertStep(WorkflowInsert::Copy); });
    connect(split_, &QPushButton::clicked, this, [this] { insertStep(WorkflowInsert::Split); });
    auto* order = new QHBoxLayout;
    up_ = action(tr("Move up"), "workflowUp");
    down_ = action(tr("Move down"), "workflowDown");
    remove_ = action(tr("Remove"), "workflowDeleteStep");
    steps_->installEventFilter(this);
    for (auto* button : {up_, down_, remove_}) order->addWidget(button);
    list->addLayout(order);
    list->addWidget(note(tr("Alt+Up and Alt+Down change the display order. Prerequisites control when work can start.")));
    connect(up_, &QPushButton::clicked, this, [this] { moveStep(-1); });
    connect(down_, &QPushButton::clicked, this, [this] { moveStep(1); });
    connect(remove_, &QPushButton::clicked, this, &Editor::removeStep);
    return page;
}

QWidget* Editor::inputList() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(note(tr("Declare inputs here. Enter values at the start of each run. Use {{input.id}} in goals or criteria.")));
    inputs_ = pairs("workflowInputs", tr("Input label"));
    layout->addWidget(inputs_, 1);
    auto* controls = new QHBoxLayout;
    auto* add = action(tr("Add input"), "workflowAddInput");
    auto* remove = action(tr("Remove"), "workflowRemoveInput");
    controls->addWidget(add);
    controls->addWidget(remove);
    controls->addStretch();
    layout->addLayout(controls);
    connect(add, &QPushButton::clicked, this, &Editor::addInput);
    connect(remove, &QPushButton::clicked, this, &Editor::removeInput);
    connect(inputs_, &QTableWidget::cellChanged, this, &Editor::editInput);
    return page;
}

QWidget* Editor::previewPage() {
    auto* page = new QSplitter(Qt::Vertical);
    summary_ = view("workflowOverview", tr("Workflow preview"));
    json_ = view("workflowJson", tr("Portable JSON"));
    page->addWidget(summary_);
    page->addWidget(json_);
    page->setStretchFactor(1, 2);
    return page;
}

void Editor::footer(QVBoxLayout* layout) {
    state_ = note();
    state_->setObjectName("workflowStatus");
    state_->setMaximumHeight(kMessageLines * uiUnit());
    layout->addWidget(state_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    next_ = buttons->addButton(tr("Review definition"), QDialogButtonBox::AcceptRole);
    next_->setObjectName("workflowConfirm");
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &Editor::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void Editor::load(int index) {
    const QSignalBlocker inputsGuard(inputs_), idGuard(id_), nameGuard(name_);
    id_->setText(plan_.id);
    name_->setText(plan_.name);
    undo_->setVisible(beforeImports_.has_value());
    inputs_->setRowCount(0);
    for (const auto& field : std::as_const(plan_.inputs)) appendPair(inputs_, field.id, field.label);
    resetList(index);
    changed();
}

void Editor::resetList(int index) {
    const QSignalBlocker listGuard(steps_), searchGuard(search_);
    search_->clear();
    steps_->clear();
    for (const auto& step : std::as_const(plan_.steps)) steps_->addItem(describe(step));
    steps_->setCurrentRow(std::min(index, steps_->count() - 1));
    select(steps_->currentRow());
}

void Editor::select(int index) {
    step_->display(plan_, index);
    up_->setEnabled(index > 0);
    down_->setEnabled(index >= 0 && index + 1 < plan_.steps.size());
    for (auto* button : {remove_, duplicate_, split_}) button->setEnabled(index >= 0);
}

void Editor::filter() {
    int first = -1;
    for (int i = 0; i < steps_->count(); ++i) {
        auto* item = steps_->item(i);
        item->setHidden(!item->text().contains(search_->text(), Qt::CaseInsensitive));
        if (!item->isHidden() && first < 0) first = i;
    }
    if (!steps_->currentItem() || steps_->currentItem()->isHidden()) steps_->setCurrentRow(first);
}

void Editor::editStep() {
    const int row = steps_->currentRow();
    if (row < 0) return;
    auto& step = plan_.steps[row];
    step_->applyTo(step);
    steps_->currentItem()->setText(describe(step));
    changed();
}

void Editor::renameStep(const QString& id) {
    const int row = steps_->currentRow();
    if (row < 0 || id == plan_.steps.at(row).id) return;
    if (!renameWorkflowStep(plan_, row, id)) {
        step_->setId(plan_.steps.at(row).id);
        state_->setText(tr("Enter a unique ID starting with a lowercase letter. Use up to 48 lowercase letters, digits or hyphens."));
        return;
    }
    for (int i = 0; i < steps_->count(); ++i) steps_->item(i)->setText(describe(plan_.steps.at(i)));
    changed();
}

void Editor::insertStep(WorkflowInsert how) {
    const int row = steps_->currentRow();
    if (how == WorkflowInsert::Split) {
        const auto affected = affectedWorkflowSteps(plan_, row);
        if (!affected.isEmpty() && !confirm(this, tr("Insert a follow-up step before %1?").arg(affected.join(", ")))) return;
    }
    const int index = insertWorkflowStep(plan_, row, how);
    if (index < 0) {
        state_->setText(tr("steps · Define 1 to 64 steps."));
        return;
    }
    resetList(index);
    panes_->tabs()->setCurrentWidget(detail_);
    step_->enterGoal();
    changed();
}

void Editor::moveStep(int distance) {
    const int current = steps_->currentRow();
    const int index = current + distance;
    if (current < 0 || index < 0 || index >= steps_->count()) return;
    plan_.steps.move(current, index);
    resetList(index);
    changed();
}

bool Editor::eventFilter(QObject* watched, QEvent* event) {
    if (watched == steps_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->modifiers() == Qt::AltModifier && (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down)) {
            moveStep(key->key() == Qt::Key_Up ? -1 : 1);
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void Editor::removeStep() {
    const int row = steps_->currentRow();
    if (row < 0) return;
    const auto affected = affectedWorkflowSteps(plan_, row);
    const auto question = affected.isEmpty() ? tr("Remove step %1?").arg(plan_.steps.at(row).id)
        : tr("Remove %1 and its prerequisite links? Review the affected steps · %2").arg(plan_.steps.at(row).id, affected.join(", "));
    if (!confirm(this, question) || !removeWorkflowStep(plan_, row, true)) return;
    resetList(row);
    changed();
}

void Editor::addInput() {
    if (plan_.inputs.size() >= WorkflowLimits::kInputs) {
        state_->setText(tr("inputs · Use at most 16 inputs."));
        return;
    }
    QSet<QString> ids;
    for (const auto& input : std::as_const(plan_.inputs)) ids.insert(input.id);
    const QString key = workflowStepId("input", ids);
    plan_.inputs.append(WorkflowInput{key, {}});
    {
        const QSignalBlocker guard(inputs_);
        appendPair(inputs_, key, {});
    }
    const int row = inputs_->rowCount() - 1;
    inputs_->setCurrentCell(row, 1);
    inputs_->editItem(inputs_->item(row, 1));
    changed();
}

void Editor::removeInput() {
    const int row = inputs_->currentRow();
    if (row < 0 || !confirm(this, tr("Remove input %1? Update any references before continuing.").arg(plan_.inputs.at(row).id))) return;
    const QSignalBlocker guard(inputs_);
    plan_.inputs.removeAt(row);
    inputs_->removeRow(row);
    changed();
}

void Editor::editInput(int row, int column) {
    const auto value = inputs_->item(row, column)->text();
    if (column == 0) {
        if (!renameWorkflowInput(plan_, row, value)) {
            const QSignalBlocker guard(inputs_);
            inputs_->item(row, 0)->setText(plan_.inputs.at(row).id);
            state_->setText(tr("Enter a unique ID starting with a lowercase letter. Use up to 48 lowercase letters, digits or hyphens."));
            return;
        }
        resetList(steps_->currentRow());
    } else plan_.inputs[row].label = value;
    changed();
}

void Editor::applyImport(const PickedWorkflow& batch) {
    if (!beforeImports_) beforeImports_ = plan_;
    original_.reset();
    if (sources_.isEmpty() && batch.sources.size() == 1 && batch.sources.first().plan
        && batch.draft.notes.sources.first().excluded == 0 && plan_.steps.isEmpty()
        && plan_.inputs.isEmpty() && plan_.id.isEmpty() && plan_.name.isEmpty()) {
        original_ = batch.sources.first().plan;
    }
    notes_.sources.append(batch.draft.notes.sources);
    sources_.append(batch.sources);
    const int offset = static_cast<int>(plan_.steps.size());
    plan_ = batch.draft.plan;
    load(offset);
    panes_->tabs()->setCurrentWidget(detail_);
}

void Editor::undoImports() {
    if (!beforeImports_ || !confirm(this, tr("Return to the draft before the first import? This discards all edits made after it."))) return;
    plan_ = *beforeImports_;
    beforeImports_.reset();
    original_.reset();
    sources_.clear();
    notes_.sources.clear();
    load(0);
    panes_->showList();
}

void Editor::changed() {
    ++revision_;
    ready_ = false;
    summary_->clear();
    json_->clear();
    next_->setEnabled(panes_->tabs()->currentWidget() != preview_);
    idle_.start();
}

void Editor::summarize() {
    if (panes_->tabs()->currentWidget() == preview_) return;
    const auto problem = workflowProblem(plan_);
    state_->setText(problem.isEmpty() ? tr("%1 steps · %2 inputs").arg(plan_.steps.size()).arg(plan_.inputs.size()) : problem);
}

void Editor::showPage() {
    if (!body_->isEnabled()) return;
    if (panes_->tabs()->currentWidget() == preview_) {
        next_->setText(tr("Use definition"));
        proofread(false);
    } else {
        ++revision_;
        ready_ = false;
        next_->setText(tr("Review definition"));
        next_->setEnabled(true);
        summarize();
    }
}

void Editor::proofread(bool finish) {
    const auto revision = ++revision_;
    idle_.stop();
    if (finish) body_->setEnabled(false);
    next_->setEnabled(false);
    state_->setText(tr("Checking workflow and selected files…"));
    background(this, [plan = plan_, project = project_, sources = sources_] { return previewWorkflow(plan, project, sources); },
               [this, revision, finish](const WorkflowPreview& result) {
        if (revision == revision_) completed(result, finish);
    });
}

void Editor::completed(const WorkflowPreview& result, bool finish) {
    body_->setEnabled(true);
    if (finish && result.error.isEmpty() && result.missing == missing_) {
        QDialog::accept();
        return;
    }
    missing_ = result.missing;
    ready_ = result.error.isEmpty();
    next_->setEnabled(ready_);
    auto text = overview(plan_, result);
    if (!notes_.sources.isEmpty()) text += "\n\n" + notes_.summary();
    summary_->setPlainText(text);
    if (ready_) {
        json_->setPlainText(QString::fromUtf8(QJsonDocument::fromJson(result.json).toJson(QJsonDocument::Indented)));
        state_->setText(finish ? tr("The list of missing paths changed. Review it again.")
                               : tr("Review the JSON and remove any private information before sharing."));
    } else {
        json_->clear();
        state_->setText(result.sourceChanged ? tr("Undo imports and select the sources again.") : tr("Correct the listed fields before continuing."));
    }
}

void Editor::accept() {
    if (!next_->isEnabled()) return;
    if (panes_->tabs()->currentWidget() != preview_) panes_->tabs()->setCurrentWidget(preview_);
    else if (ready_) proofread(true);
}

}  // namespace

std::optional<WorkflowDefinition> editWorkflow(QWidget* parent, const QString& project, const WorkflowDefinition& initial,
                                               bool importSources, WorkflowImportNotes* notes,
                                               std::optional<WorkflowDefinition>* original) {
    std::optional<workflowUi::PickedWorkflow> picked;
    if (importSources) {
        picked = workflowUi::pickSources(parent, project, initial, {});
        if (!picked) return {};
    }
    QPointer<Editor> dialog = new Editor(parent, project, initial, picked);
    std::optional<WorkflowDefinition> result;
    if (dialog->exec() == QDialog::Accepted && dialog) {
        result = dialog->plan();
        if (notes) *notes = dialog->notes();
        if (original) *original = dialog->original();
    }
    delete dialog.data();
    return result;
}

}  // namespace je
