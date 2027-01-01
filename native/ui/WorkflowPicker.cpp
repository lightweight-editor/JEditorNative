#include "ui/WorkflowPicker.h"

#include "ui/WorkflowRows.h"
#include "ui/WorkflowWidgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableView>
#include <QTextBlock>
#include <QVBoxLayout>

namespace je::workflowUi {
namespace {

using Type = WorkflowSourceKind;
using Row = WorkflowCandidate;
using Choice = WorkflowChoice;
constexpr int kWidth = 1040;
constexpr int kHeight = 710;
constexpr int kPasteWidth = 630;
constexpr int kPasteHeight = 370;
constexpr int kStatusWidth = 130;
constexpr int kLineWidth = 52;

QComboBox* combo(const QString& name, const QString& title) {
    auto* box = new QComboBox;
    box->setObjectName(name);
    box->setAccessibleName(title);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    return box;
}

QComboBox* types() {
    auto* box = combo("workflowSourceType", Rows::tr("Source type"));
    box->addItem(Rows::tr("Auto-detect"), static_cast<int>(Type::Auto));
    box->addItem(QStringLiteral("Markdown"), static_cast<int>(Type::Markdown));
    box->addItem(Rows::tr("Project instructions"), static_cast<int>(Type::Instructions));
    box->addItem(QStringLiteral("JSON"), static_cast<int>(Type::Json));
    box->addItem(QStringLiteral("YAML"), static_cast<int>(Type::Yaml));
    box->addItem(Rows::tr("Script"), static_cast<int>(Type::Script));
    box->addItem(Rows::tr("CLI command"), static_cast<int>(Type::Command));
    box->addItem(QStringLiteral("CI"), static_cast<int>(Type::Ci));
    box->addItem(Rows::tr("JUnit XML report"), static_cast<int>(Type::Report));
    return box;
}

std::optional<QString> pasted(QWidget* parent, QComboBox* type) {
    QDialog dialog(parent);
    dialog.setObjectName("workflowPasteDialog");
    dialog.setWindowTitle(Rows::tr("Paste a workflow source"));
    dialog.resize(scaled(kPasteWidth), scaled(kPasteHeight));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(note(Rows::tr("Paste plain text without credentials. Choose CLI command for a command line.")));
    auto* choice = types();
    choice->setObjectName("workflowPasteType");
    choice->setCurrentIndex(type->currentIndex());
    layout->addWidget(choice);
    auto* text = new QPlainTextEdit;
    text->setObjectName("workflowPasteText");
    text->setAccessibleName(dialog.windowTitle());
    text->setTabChangesFocus(true);
    layout->addWidget(text);
    text->setFocus();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setObjectName("workflowPasteOk");
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return {};
    type->setCurrentIndex(choice->currentIndex());
    return text->document()->toRawText().replace(QChar::ParagraphSeparator, u'\n');
}

QString sourceTitle(const WorkflowSource& input, int index) {
    const auto name = input.path.isEmpty() ? Rows::tr("Pasted text") : QFileInfo(input.path).fileName();
    return QString::number(index + 1) + QStringLiteral(" · ") + name + (input.error.isEmpty() ? QString() : " · " + Rows::tr("Error"));
}

QString resultText(const WorkflowDraft& draft) {
    QStringList lines;
    for (const auto& step : draft.plan.steps) {
        QString detail = step.id;
        if (!step.needs.isEmpty()) detail += QStringLiteral(" ← ") + step.needs.join(", ");
        lines.append(detail + QStringLiteral(" · ") + step.goal);
        if (const auto* work = step.handoff()) {
            lines.append("  " + Rows::tr("Handoff") + " · " + work->scope.join(", "));
            for (const auto& item : work->criteria) lines.append("  " + item.id + " · " + item.text);
        }
        if (const auto* check = step.check()) lines.append("  " + Rows::tr("Needs binding") + " · " + check->slot);
    }
    lines.append(draft.differences);
    if (!draft.error.isEmpty()) lines.append(draft.error);
    return lines.join(u'\n');
}

class Picker final : public QDialog {
public:
    Picker(QWidget* parent, const QString& project, const WorkflowDefinition& initial, const QList<WorkflowSource>& previous);
    PickedWorkflow picked() const { return {draft_, rows_->sources()}; }

private:
    void actions(QVBoxLayout* layout);
    QWidget* list();
    QWidget* details();
    void mapping(QVBoxLayout* layout);
    void footer(QVBoxLayout* layout);
    void read(const QStringList& paths, const std::optional<QString>& text);
    void busy(bool working);
    void sources();
    void activate(int index);
    void filters();
    void checkVisible(bool include);
    int current() const;
    void select();
    void options(const Row& row, const Choice& choice);
    void edit();
    void destinations(const WorkflowDefinition& plan);
    void refresh(bool reset = true);
    void accept() override;

    QString project_;
    WorkflowDefinition initial_;
    QList<WorkflowSource> previous_;
    Rows* rows_ = new Rows(this);
    Filter* filter_ = new Filter(rows_);
    QWidget* body_ = new QWidget;
    Panes* panes_ = nullptr;
    QWidget* details_ = nullptr;
    QComboBox* type_ = nullptr;
    QComboBox* source_ = nullptr;
    QLineEdit* path_ = nullptr;
    QLineEdit* prefix_ = nullptr;
    QComboBox* group_ = nullptr;
    QComboBox* status_ = nullptr;
    QLineEdit* search_ = nullptr;
    QTableView* items_ = nullptr;
    QPlainTextEdit* original_ = nullptr;
    QPlainTextEdit* result_ = nullptr;
    QLabel* explanation_ = nullptr;
    QCheckBox* include_ = nullptr;
    QComboBox* use_ = nullptr;
    QComboBox* destination_ = nullptr;
    QLineEdit* title_ = nullptr;
    QLineEdit* id_ = nullptr;
    QCheckBox* chain_ = nullptr;
    QCheckBox* waive_ = nullptr;
    QCheckBox* reviewed_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* next_ = nullptr;
    WorkflowDraft draft_;
    bool loading_ = false;
};

Picker::Picker(QWidget* parent, const QString& project, const WorkflowDefinition& initial, const QList<WorkflowSource>& previous)
    : QDialog(parent), project_(project), initial_(initial), previous_(previous) {
    setObjectName("workflowPicker");
    setWindowTitle(tr("Import workflow sources"));
    resize(scaled(kWidth), scaled(kHeight));
    auto* layout = new QVBoxLayout(this);
    auto* controls = new QVBoxLayout(body_);
    controls->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(body_, 1);
    actions(controls);
    panes_ = new Panes(list(), tr("Source"), "workflowSourceTabs");
    details_ = scrollable(details());
    panes_->tabs()->addTab(details_, tr("Map item"));
    controls->addWidget(panes_, 1);
    footer(layout);
    connect(source_, &QComboBox::currentIndexChanged, this, &Picker::activate);
    connect(rows_, &Rows::selectionEdited, this, [this] { refresh(); });
    connect(items_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this] { select(); });
    connect(items_, &QTableView::activated, this, [this] { panes_->tabs()->setCurrentWidget(details_); });
    connect(group_, &QComboBox::currentIndexChanged, this, [this] { filters(); });
    connect(status_, &QComboBox::currentIndexChanged, this, [this] { filters(); });
    connect(search_, &QLineEdit::textChanged, this, [this] { filters(); });
    sources();
}

void Picker::actions(QVBoxLayout* layout) {
    auto* files = new QHBoxLayout;
    type_ = types();
    auto* open = action(tr("Open files…"), "workflowOpen");
    auto* paste = action(tr("Paste text…"), "workflowPaste");
    files->addWidget(type_, 1);
    files->addWidget(open);
    files->addWidget(paste);
    layout->addLayout(files);
    auto* batch = new QHBoxLayout;
    source_ = combo("workflowSources", tr("Source"));
    prefix_ = line("workflowPrefix", tr("Prefix imported IDs"));
    prefix_->setPlaceholderText(tr("Optional ID prefix"));
    auto* remove = action(tr("Remove source"), "workflowRemoveSource");
    batch->addWidget(source_, 3);
    batch->addWidget(prefix_, 1);
    batch->addWidget(remove);
    layout->addLayout(batch);
    path_ = line("workflowSourcePath", tr("Source location"));
    path_->setReadOnly(true);
    layout->addWidget(path_);
    connect(prefix_, &QLineEdit::textEdited, rows_, &Rows::setPrefix);
    connect(open, &QPushButton::clicked, this, [this] {
        auto paths = QFileDialog::getOpenFileNames(this, tr("Open files…"), project_);
        if (!paths.isEmpty()) read(paths, {});
    });
    connect(paste, &QPushButton::clicked, this, [this] {
        const auto text = pasted(this, type_);
        if (text) read({}, text);
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        rows_->removeCurrent();
        sources();
    });
}

QWidget* Picker::list() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    search_ = line("workflowSourceSearch", tr("Filter source items"));
    search_->setPlaceholderText(search_->accessibleName());
    search_->setClearButtonEnabled(true);
    layout->addWidget(search_);
    auto* pick = new QHBoxLayout;
    group_ = combo("workflowGroup", tr("Section or field"));
    status_ = combo("workflowCategory", tr("Status"));
    status_->addItems({tr("All items"), tr("Available"), tr("Needs binding"), tr("Needs a decision"), tr("Reference only"), tr("Selected")});
    pick->addWidget(group_, 1);
    pick->addWidget(status_, 1);
    layout->addLayout(pick);
    items_ = new QTableView;
    items_->setObjectName("workflowSourceItems");
    items_->setAccessibleName(tr("Source items"));
    items_->setModel(filter_);
    items_->setSelectionBehavior(QAbstractItemView::SelectRows);
    items_->setSelectionMode(QAbstractItemView::SingleSelection);
    items_->horizontalHeader()->setSectionResizeMode(Rows::Item, QHeaderView::Stretch);
    items_->setColumnWidth(Rows::Status, scaled(kStatusWidth));
    items_->setColumnWidth(Rows::Line, scaled(kLineWidth));
    items_->verticalHeader()->hide();
    items_->setWordWrap(false);
    layout->addWidget(items_, 3);
    auto* buttons = new QHBoxLayout;
    auto* select = action(tr("Select available items"), "workflowSelectRows");
    auto* clear = action(tr("Clear visible"), "workflowClearRows");
    connect(select, &QPushButton::clicked, this, [this] { checkVisible(true); });
    connect(clear, &QPushButton::clicked, this, [this] { checkVisible(false); });
    buttons->addWidget(select);
    buttons->addWidget(clear);
    layout->addLayout(buttons);
    original_ = view("workflowOriginal", tr("Original source"));
    original_->setLineWrapMode(QPlainTextEdit::NoWrap);
    original_->setPlaceholderText(tr("Open a file or paste a list, instructions, a CI definition or a command. Nothing runs during import."));
    layout->addWidget(original_, 2);
    return page;
}

QWidget* Picker::details() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    include_ = new QCheckBox(tr("Include this item"));
    include_->setObjectName("workflowIncludeRow");
    layout->addWidget(include_);
    explanation_ = note();
    layout->addWidget(explanation_);
    mapping(layout);
    layout->addWidget(note(tr("Draft and exclusions")));
    result_ = view("workflowDraftPreview", tr("Draft and exclusions"));
    layout->addWidget(result_, 1);
    chain_ = new QCheckBox(tr("Chain list items in the order selected"));
    chain_->setObjectName("workflowChain");
    chain_->setChecked(true);
    waive_ = new QCheckBox(tr("Drop prerequisites excluded from this import"));
    waive_->setObjectName("workflowOmitNeeds");
    layout->addWidget(chain_);
    layout->addWidget(waive_);
    connect(chain_, &QCheckBox::toggled, this, [this] { refresh(); });
    connect(waive_, &QCheckBox::toggled, this, [this] { refresh(); });
    connect(include_, &QCheckBox::clicked, this, [this](bool on) { rows_->checkRows({current()}, on); });
    return page;
}

void Picker::mapping(QVBoxLayout* layout) {
    auto* fields = new QFormLayout;
    fields->setRowWrapPolicy(QFormLayout::WrapLongRows);
    fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    use_ = combo("workflowUse", tr("Use as"));
    title_ = line("workflowText", tr("Text or purpose"));
    id_ = line("workflowItemId", tr("Step or criterion ID"));
    id_->setPlaceholderText(tr("Suggest an ID from the text"));
    destination_ = combo("workflowDestination", tr("Destination step"));
    destination_->setEditable(true);
    destination_->setInsertPolicy(QComboBox::NoInsert);
    fields->addRow(tr("Use as"), use_);
    fields->addRow(tr("Text or purpose"), title_);
    fields->addRow(tr("ID"), id_);
    fields->addRow(tr("Destination step"), destination_);
    layout->addLayout(fields);
    connect(use_, &QComboBox::currentIndexChanged, this, [this] { edit(); });
    connect(destination_, &QComboBox::currentTextChanged, this, [this] { edit(); });
    connect(title_, &QLineEdit::textEdited, this, [this] { edit(); });
    connect(id_, &QLineEdit::textEdited, this, [this] { edit(); });
}

void Picker::footer(QVBoxLayout* layout) {
    reviewed_ = new QCheckBox(tr("I reviewed the omissions and changes."));
    reviewed_->setAccessibleDescription(tr("I reviewed the exclusions, substitutions and conflicting instructions."));
    reviewed_->setObjectName("workflowReviewChanges");
    connect(reviewed_, &QCheckBox::clicked, this, [this] { refresh(false); });
    layout->addWidget(reviewed_);
    message_ = note();
    message_->setObjectName("workflowImportMessage");
    layout->addWidget(message_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    next_ = buttons->addButton(tr("Continue to editor"), QDialogButtonBox::AcceptRole);
    next_->setObjectName("workflowContinue");
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &Picker::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void Picker::read(const QStringList& paths, const std::optional<QString>& text) {
    const auto used = previous_.size() + rows_->sources().size();
    if (used + paths.size() + (text ? 1 : 0) > WorkflowLimits::kSources) {
        message_->setText(tr("Choose 1 to 16 workflow sources."));
        return;
    }
    if (text && (!text->isValidUtf16() || text->size() > WorkflowLimits::kBytes)) {
        message_->setText(tr("Use UTF-8 text of at most 256 KiB."));
        return;
    }
    busy(true);
    const auto kind = static_cast<Type>(type_->currentData().toInt());
    qsizetype budget = WorkflowLimits::kTotalBytes;
    for (const auto& input : previous_ + rows_->sources()) budget -= input.bytes;
    background(this, [paths, text, kind, project = project_, budget]() mutable {
        QList<WorkflowSource> batch;
        if (text) batch.append(inspectWorkflowSource(text->toUtf8(), kind, {}, project));
        for (const auto& path : paths) {
            WorkflowSource source;
            source.path = path;
            if (budget > 0) source = readWorkflowSource(path, kind, project);
            if (budget <= 0 || source.bytes > budget) {
                source.original.clear();
                source.rows.clear();
                source.plan.reset();
                source.error = tr("This file exceeds the 1 MiB total. Remove it or choose fewer sources.");
            } else budget -= source.bytes;
            batch.append(std::move(source));
        }
        return batch;
    }, [this](const QList<WorkflowSource>& batch) {
        busy(false);
        rows_->append(batch);
        sources();
        panes_->showList();
        items_->setFocus();
    });
}

void Picker::busy(bool working) {
    body_->setEnabled(!working);
    reviewed_->setEnabled(!working);
    next_->setEnabled(!working && draft_.error.isEmpty());
    if (working) message_->setText(tr("Checking selected sources…"));
}

void Picker::sources() {
    const QSignalBlocker guard(source_);
    source_->clear();
    int i = 0;
    for (const auto& input : rows_->sources()) source_->addItem(sourceTitle(input, i++));
    source_->setCurrentIndex(rows_->active());
    activate(rows_->active());
    refresh();
}

void Picker::activate(int index) {
    rows_->activate(index);
    const auto* source = rows_->source();
    const QSignalBlocker groupGuard(group_), statusGuard(status_), searchGuard(search_);
    group_->clear();
    group_->addItem(tr("All sections and fields"));
    status_->setCurrentIndex(0);
    search_->clear();
    prefix_->setVisible(source && source->plan);
    prefix_->setText(rows_->prefix());
    path_->setVisible(source && !source->path.isEmpty());
    if (source) {
        QSet<QString> groups;
        for (const auto& item : source->rows) {
            if (item.group.isEmpty() || groups.contains(item.group)) continue;
            groups.insert(item.group);
            group_->addItem(item.group, item.group);
        }
        const auto path = QDir::toNativeSeparators(source->path);
        if (source->kind == Type::Instructions && !path.isEmpty()) {
            const auto folder = QDir::toNativeSeparators(QFileInfo(source->path).absolutePath());
            path_->setText(tr("%1 · Check instructions for %2").arg(path, folder));
        } else path_->setText(path);
        path_->setCursorPosition(0);
        original_->setPlainText(source->error.isEmpty() ? source->original : source->error);
    } else original_->clear();
    filters();
    select();
}

void Picker::filters() {
    filter_->show(group_->currentData().toString(), static_cast<Rows::Category>(status_->currentIndex()), search_->text());
    if (filter_->rowCount() > 0 && !items_->currentIndex().isValid()) items_->setCurrentIndex(filter_->index(0, 0));
}

void Picker::checkVisible(bool include) {
    QList<int> visible;
    for (int i = 0; i < filter_->rowCount(); ++i) {
        const auto index = filter_->mapToSource(filter_->index(i, 0)).row();
        const auto category = rows_->category(index);
        if (include && (category == Rows::Decision || category == Rows::Reference)) continue;
        visible.append(index);
        if (include && visible.size() > WorkflowLimits::kSteps) {
            message_->setText(tr("Narrow the selection to at most 64 steps."));
            return;
        }
    }
    rows_->checkRows(visible, include);
}

int Picker::current() const {
    return filter_->mapToSource(items_->currentIndex()).row();
}

void Picker::select() {
    const int index = current();
    const auto* item = rows_->row(index);
    const auto editable = item && item->kind != Row::Reference;
    loading_ = true;
    include_->setEnabled(editable);
    include_->setChecked(editable && rows_->checked(index));
    if (item) {
        const auto choice = rows_->choice(index);
        options(*item, choice);
        const auto line = tr("Line %1").arg(item->line);
        QStringList info{line};
        if (!item->field.isEmpty()) info.append(item->field);
        if (!item->reason.isEmpty()) info.append(item->reason);
        if (!item->upstream.isEmpty()) info.append(tr("Prerequisites") + " · " + item->upstream.join(", "));
        explanation_->setText(info.join(" · "));
        QTextCursor cursor(original_->document()->findBlockByNumber(item->line - 1));
        cursor.select(QTextCursor::LineUnderCursor);
        original_->setTextCursor(cursor);
        original_->centerCursor();
    } else {
        explanation_->setText(tr("Choose a source item to see its location and destination."));
        title_->clear();
        id_->clear();
        use_->clear();
        destination_->clearEditText();
        id_->setEnabled(false);
        destination_->setEnabled(false);
    }
    use_->setEnabled(editable && use_->count() > 1);
    title_->setEnabled(editable && item->kind != Row::Report);
    loading_ = false;
}

void Picker::options(const Row& row, const Choice& choice) {
    use_->clear();
    if (row.kind == Row::Definition) use_->addItem(tr("Keep the original step"), Choice::Step);
    else if (row.kind == Row::Report) use_->addItem(tr("Attach as a reference"), Choice::Attachment);
    else if (row.kind == Row::Check || row.kind == Row::CiStep) use_->addItem(tr("Local check"), Choice::Check);
    else if (row.kind != Row::Reference) {
        use_->addItem(tr("Manual"), Choice::Step);
        use_->addItem(tr("Review · read only"), Choice::Review);
        use_->addItem(tr("Local check"), Choice::Check);
        use_->addItem(tr("Append to goal"), Choice::Goal);
        use_->addItem(tr("Add criterion"), Choice::Criterion);
    }
    use_->setCurrentIndex(use_->findData(choice.use));
    destination_->setEditText(choice.destination);
    destination_->setEnabled(choice.use == Choice::Goal || choice.use == Choice::Criterion || choice.use == Choice::Attachment);
    title_->setText(choice.text.isNull() ? row.title : choice.text);
    id_->setText(choice.id);
    id_->setEnabled(row.kind != Row::Reference && choice.use != Choice::Goal && choice.use != Choice::Attachment);
    id_->setPlaceholderText(row.kind == Row::Definition ? rows_->source()->plan->steps.at(row.step).id : tr("Suggest an ID from the text"));
}

void Picker::edit() {
    const int index = current();
    const auto* item = rows_->row(index);
    if (!item || loading_ || item->kind == Row::Reference) return;
    Choice choice{rows_->active(), index, static_cast<Choice::Use>(use_->currentData().toInt())};
    if (title_->text() != item->title) choice.text = title_->text().isEmpty() ? QStringLiteral("") : title_->text();
    choice.destination = destination_->currentText();
    const bool attach = choice.use == Choice::Goal || choice.use == Choice::Criterion || choice.use == Choice::Attachment;
    destination_->setEnabled(attach);
    id_->setEnabled(choice.use != Choice::Goal && choice.use != Choice::Attachment);
    if (id_->isEnabled()) choice.id = id_->text();
    rows_->update(choice);
}

void Picker::destinations(const WorkflowDefinition& plan) {
    const QSignalBlocker guard(destination_);
    const auto target = destination_->currentText();
    destination_->clear();
    for (const auto& step : plan.steps) destination_->addItem(step.id);
    destination_->setEditText(target);
}

void Picker::refresh(bool reset) {
    if (reset) reviewed_->setChecked(false);
    auto selected = rows_->selections();
    selected.sequential = chain_->isChecked();
    selected.omitMissing = waive_->isChecked();
    selected.reviewed = reviewed_->isChecked();
    draft_ = composeWorkflow(initial_, rows_->sources(), selected);
    if (!rows_->sources().isEmpty()) {
        const auto issue = workflowSourceProblem(previous_ + rows_->sources());
        if (!issue.isEmpty()) draft_.error = issue;
    }
    result_->setPlainText(resultText(draft_));
    include_->setChecked(rows_->checked(current()));
    destinations(draft_.plan);
    reviewed_->setVisible(!draft_.differences.isEmpty());
    next_->setEnabled(draft_.error.isEmpty());
    message_->setText(draft_.error.isEmpty() ? tr("%1 selected · %2 steps in draft").arg(selected.choices.size()).arg(draft_.plan.steps.size())
                                              : draft_.error);
}

void Picker::accept() {
    if (!next_->isEnabled()) return;
    busy(true);
    background(this, [sources = previous_ + rows_->sources()] { return verifyWorkflowSources(sources); }, [this](const QString& error) {
        busy(false);
        if (error.isEmpty()) QDialog::accept();
        else message_->setText(error);
    });
}

}  // namespace

std::optional<PickedWorkflow> pickSources(QWidget* parent, const QString& project, const WorkflowDefinition& initial,
                                          const QList<WorkflowSource>& previous) {
    QPointer<Picker> dialog = new Picker(parent, project, initial, previous);
    std::optional<PickedWorkflow> result;
    if (dialog->exec() == QDialog::Accepted && dialog) result = dialog->picked();
    delete dialog.data();
    return result;
}

}  // namespace je::workflowUi
