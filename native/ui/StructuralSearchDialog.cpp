#include "ui/StructuralSearchDialog.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/Settings.h"
#include "core/TextSearch.h"
#include "ui/CodeEditor.h"
#include "ui/ItemViewKeys.h"
#include "ui/ReplaceJob.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPromise>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringDecoder>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

enum ScopeChoice { CurrentFile, Selection, Project };
enum VariableColumn { NameColumn, TextColumn, InvertColumn, MinColumn, MaxColumn, VariableColumns };
enum ResultColumn { MatchColumn, ReplacementColumn };

// PyCharm 把範本存在 IDE 層級，不分專案 / PyCharm keeps templates at the IDE level, not per project.
constexpr char kTemplatesKey[] = "structuralSearch/templates";
constexpr char kLastTemplateKey[] = "structuralSearch/last";
constexpr int kDialogWidth = 760;
constexpr int kDialogHeight = 660;
constexpr int kMaxCount = 999;
constexpr int kMaxResults = 5000;
constexpr int kPreviewLength = 160;
constexpr int kRefreshDelayMs = 250;
constexpr int kTemplateStretch = 2;
constexpr int kResultStretch = 3;
constexpr int kFileRole = Qt::UserRole + 1;
constexpr int kHitRole = Qt::UserRole + 2;

bool isPythonFile(const QString& path) {
    return path.endsWith(QStringLiteral(".py"), Qt::CaseInsensitive) || path.endsWith(QStringLiteral(".pyi"), Qt::CaseInsensitive);
}

QString previewOf(const QString& text) {
    QString first = text.section(u'\n', 0, 0).trimmed();
    if (text.trimmed().contains(u'\n')) {
        first += QStringLiteral(" …");
    }
    return first.left(kPreviewLength);
}

// 字元位移換成 LSP 的行與欄；欄從行首算起，和 ReplaceJob 讀原始換行的方式一致
// Offsets become LSP lines and columns counted from the line start, as ReplaceJob reads raw newlines.
class LineIndex {
public:
    explicit LineIndex(const QString& text) {
        starts_.append(0);
        for (qsizetype at = text.indexOf(u'\n'); at >= 0; at = text.indexOf(u'\n', at + 1)) {
            starts_.append(at + 1);
        }
    }

    LspPosition at(int offset) const {
        const auto next = std::upper_bound(starts_.cbegin(), starts_.cend(), static_cast<qsizetype>(offset));
        const auto line = static_cast<int>(next - starts_.cbegin()) - 1;
        return {line, offset - static_cast<int>(starts_.at(line))};
    }

private:
    QList<qsizetype> starts_;
};

// 和 Find in Files 相同的上限與二進位檔判斷；解碼失敗的檔案不能安全地寫回，直接略過
// The same limits and binary check as Find in Files; a file that fails to decode cannot be written back safely.
bool readSource(const QString& path, QString* text) {
    QFile file(path);
    if (file.size() > ProjectSearch::kMaxFileSize || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray bytes = file.read(ProjectSearch::kMaxFileSize + 1);
    if (bytes.size() > ProjectSearch::kMaxFileSize || file.error() != QFile::NoError || bytes.contains('\0')) {
        return false;
    }
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    // 解碼器去掉 BOM，和 ReplaceJob 計算位置的方式相同 / The decoder drops a BOM, as ReplaceJob does for positions.
    *text = decoder.decode(bytes);
    return !decoder.hasError();
}

StructuralFileHits matchFile(const StructuralSearch& search, const StructuralFileJob& job, const QString& text, bool replace,
                             int room, const std::atomic_bool& cancel) {
    StructuralScope scope;
    scope.start = job.start;
    scope.end = job.end;
    scope.nested = !replace;
    scope.maxMatches = room;
    scope.cancel = &cancel;
    StructuralFileHits file{job.path, job.snapshot, {}};
    const QList<StructuralMatch> matches = search.findMatches(text, scope);
    if (matches.isEmpty()) {
        return file;
    }
    const LineIndex lines(text);
    for (const StructuralMatch& match : matches) {
        StructuralHit hit{{lines.at(match.start), lines.at(match.end)}, previewOf(text.mid(match.start, match.end - match.start)), {}};
        if (replace) {
            hit.replacement = search.replacementFor(text, match);
        }
        file.hits.append(hit);
    }
    return file;
}

void searchFiles(QPromise<QList<StructuralFileHits>>& promise, const StructuralSearch& search,
                 const QList<StructuralFileJob>& jobs, bool replace, const std::atomic_bool& cancel) {
    QList<StructuralFileHits> results;
    int total = 0;
    promise.setProgressRange(0, static_cast<int>(jobs.size()));
    for (qsizetype i = 0; i < jobs.size() && !cancel.load() && total < kMaxResults; ++i) {
        promise.setProgressValue(static_cast<int>(i));
        const StructuralFileJob& job = jobs.at(i);
        QString text = job.buffer;
        if (job.snapshot < 0 && !readSource(job.path, &text)) {
            continue;
        }
        StructuralFileHits file = matchFile(search, job, text, replace, kMaxResults - total, cancel);
        total += static_cast<int>(file.hits.size());
        if (!file.hits.isEmpty()) {
            results.append(std::move(file));
        }
    }
    promise.setProgressValue(static_cast<int>(jobs.size()));
    promise.addResult(std::move(results));
}

}  // namespace

StructuralSearchDialog::StructuralSearchDialog(FileIndex* index, StructuralSearchHooks hooks, QWidget* parent)
    : QDialog(parent), index_(index), hooks_(std::move(hooks)), refresh_(new QTimer(this)) {
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    auto* layout = new QVBoxLayout(this);
    createTemplateRow(layout);
    search_ = new QPlainTextEdit(this);
    search_->setPlaceholderText(tr("Python code with $variables$, for example: $x$ == None"));
    replacementLabel_ = new QLabel(tr("Replace template:"), this);
    replacement_ = new QPlainTextEdit(this);
    replacement_->setPlaceholderText(tr("The replacement, with the same $variables$, for example: $x$ is None"));
    for (QPlainTextEdit* editor : {search_, replacement_}) {
        editor->setFont(editorFont());
        editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    }
    layout->addWidget(new QLabel(tr("Search template:"), this));
    layout->addWidget(search_, kTemplateStretch);
    layout->addWidget(replacementLabel_);
    layout->addWidget(replacement_, kTemplateStretch);
    createVariablesTable();
    layout->addWidget(new QLabel(tr("Variables:"), this));
    layout->addWidget(variables_, kTemplateStretch);
    createControls(layout);
    wireActions();
    loadTemplates();
    setReplaceMode(false);
}

StructuralSearchDialog::~StructuralSearchDialog() {
    cancelSearch();
}

void StructuralSearchDialog::showFor(QWidget* window, FileIndex* index, const StructuralSearchHooks& hooks, bool replace) {
    auto* dialog = window->findChild<StructuralSearchDialog*>(QString(), Qt::FindDirectChildrenOnly);
    if (dialog == nullptr) {
        dialog = new StructuralSearchDialog(index, hooks, window);
    }
    dialog->setReplaceMode(replace);
    // 選取多行時多半是要在選取範圍內找 / A multi-line selection usually means searching inside it.
    const CodeEditor* editor = hooks.currentEditor ? hooks.currentEditor() : nullptr;
    if (editor != nullptr && editor->textCursor().selectedText().contains(QChar(QChar::ParagraphSeparator))) {
        dialog->scope_->setCurrentIndex(Selection);
    }
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    dialog->search_->setFocus();
}

void StructuralSearchDialog::setReplaceMode(bool replace) {
    replaceMode_ = replace;
    setWindowTitle(replace ? tr("Replace Structurally") : tr("Search Structurally"));
    for (QWidget* widget : std::initializer_list<QWidget*>{replacementLabel_, replacement_, replaceSelected_, replaceAll_}) {
        widget->setVisible(replace);
    }
    // 搜尋模式的結果沒有取代文字，不能拿來取代；進行中的搜尋也一併停掉
    // Results from search mode carry no replacement text, so they go, together with any running search.
    if (replace != searchedReplacing_) {
        cancelSearch();
        clearResults();
        status_->clear();
    }
}

void StructuralSearchDialog::createTemplateRow(QVBoxLayout* layout) {
    templates_ = new QComboBox(this);
    auto* save = new QPushButton(tr("Save Template…"), this);
    deleteTemplate_ = new QPushButton(tr("Delete Template"), this);
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Template:"), this));
    row->addWidget(templates_, 1);
    row->addWidget(save);
    row->addWidget(deleteTemplate_);
    layout->addLayout(row);
    connect(save, &QPushButton::clicked, this, &StructuralSearchDialog::saveTemplate);
    connect(deleteTemplate_, &QPushButton::clicked, this, &StructuralSearchDialog::deleteTemplate);
    connect(templates_, &QComboBox::activated, this, &StructuralSearchDialog::applyTemplate);
    connect(templates_, &QComboBox::currentIndexChanged, this, [this] {
        const QVariant index = templates_->currentData();
        deleteTemplate_->setEnabled(index.isValid() && index.toInt() >= builtinCount_);
    });
}

void StructuralSearchDialog::createVariablesTable() {
    variables_ = new QTableWidget(0, VariableColumns, this);
    variables_->setHorizontalHeaderLabels({tr("Variable"), tr("Text (regex)"), tr("Invert"), tr("Min"), tr("Max")});
    variables_->verticalHeader()->hide();
    variables_->setSelectionMode(QAbstractItemView::NoSelection);
    QHeaderView* header = variables_->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::ResizeToContents);
    header->setSectionResizeMode(TextColumn, QHeaderView::Stretch);
    variables_->setToolTip(tr("Min and Max count siblings when a variable fills an argument, parameter or statement slot."));
}

void StructuralSearchDialog::createControls(QVBoxLayout* layout) {
    target_ = new QComboBox(this);
    scope_ = new QComboBox(this);
    scope_->addItems({tr("Current file"), tr("Selection"), tr("Project")});
    find_ = new QPushButton(tr("Find"), this);
    find_->setDefault(true);
    replaceSelected_ = new QPushButton(tr("Replace Selected"), this);
    replaceAll_ = new QPushButton(tr("Replace All"), this);
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Target:"), this));
    row->addWidget(target_);
    row->addWidget(new QLabel(tr("Scope:"), this));
    row->addWidget(scope_);
    row->addStretch(1);
    row->addWidget(find_);
    row->addWidget(replaceSelected_);
    row->addWidget(replaceAll_);
    layout->addLayout(row);
    status_ = new QLabel(this);
    status_->setTextFormat(Qt::PlainText);
    layout->addWidget(status_);
    results_ = new QTreeWidget(this);
    results_->setHeaderLabels({tr("Match"), tr("Replacement")});
    results_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    results_->setUniformRowHeights(true);
    layout->addWidget(results_, kResultStretch);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    refreshTargets({});
}

void StructuralSearchDialog::wireActions() {
    refresh_->setSingleShot(true);
    refresh_->setInterval(kRefreshDelayMs);
    connect(search_, &QPlainTextEdit::textChanged, refresh_, qOverload<>(&QTimer::start));
    connect(refresh_, &QTimer::timeout, this, &StructuralSearchDialog::refreshVariables);
    connect(find_, &QPushButton::clicked, this, &StructuralSearchDialog::startSearch);
    connect(replaceSelected_, &QPushButton::clicked, this, [this] { replaceHits(false); });
    connect(replaceAll_, &QPushButton::clicked, this, [this] { replaceHits(true); });
    activateOnReturn(results_);
    connect(results_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) { openHit(item); });
    if (index_ == nullptr) {
        return;
    }
    connect(index_, &FileIndex::ready, this, [this] {
        if (waitingForIndex_) {
            waitingForIndex_ = false;
            startSearch();
        }
    });
    connect(index_, &FileIndex::projectChanged, this, [this] {
        cancelSearch();
        clearResults();
        status_->clear();
    });
}

void StructuralSearchDialog::loadTemplates() {
    const auto settings = openSettings();
    templateList_ = builtinStructuralTemplates();
    builtinCount_ = static_cast<int>(templateList_.size());
    templateList_.append(loadStructuralTemplates(settings->value(QLatin1StringView(kTemplatesKey)).toByteArray()));
    populateTemplates();
    const auto last = loadStructuralTemplates(settings->value(QLatin1StringView(kLastTemplateKey)).toByteArray());
    if (!last.isEmpty()) {
        showTemplate(last.first());
    }
}

void StructuralSearchDialog::populateTemplates() {
    const QSignalBlocker blocker(templates_);
    templates_->clear();
    templates_->addItem(tr("Choose a template…"));
    for (int i = 0; i < templateList_.size(); ++i) {
        const QString& name = templateList_.at(i).name;
        templates_->addItem(i < builtinCount_ ? name : tr("%1 (saved)").arg(name), i);
    }
    deleteTemplate_->setEnabled(false);
}

void StructuralSearchDialog::applyTemplate(int comboIndex) {
    const QVariant index = templates_->itemData(comboIndex);
    if (index.isValid() && index.toInt() < templateList_.size()) {
        showTemplate(templateList_.at(index.toInt()));
    }
    deleteTemplate_->setEnabled(index.isValid() && index.toInt() >= builtinCount_);
}

void StructuralSearchDialog::showTemplate(const StructuralTemplate& entry) {
    editedCounts_.clear();
    search_->setPlainText(entry.search);
    replacement_->setPlainText(entry.replacement);
    // 範本存下來的條件優先於預設值 / The template's own constraints win over the defaults.
    QList<StructuralVariable> variables = defaultStructuralVariables(entry.search);
    for (StructuralVariable& variable : variables) {
        const auto given = std::find_if(entry.variables.cbegin(), entry.variables.cend(),
                                        [&](const StructuralVariable& saved) { return saved.name == variable.name; });
        if (given != entry.variables.cend()) {
            variable = *given;
            editedCounts_.insert(variable.name);
        }
    }
    setTableVariables(variables);
    refreshTargets(structuralVariableNames(entry.search));
    target_->setCurrentIndex(std::max(0, target_->findData(entry.target)));
    refresh_->stop();
}

void StructuralSearchDialog::saveTemplate() {
    const QVariant current = templates_->currentData();
    const QString suggestion = current.isValid() && current.toInt() >= builtinCount_ ? templateList_.at(current.toInt()).name : QString();
    bool accepted = false;
    const QString name =
        QInputDialog::getText(this, tr("Save Template"), tr("Template name:"), QLineEdit::Normal, suggestion, &accepted).trimmed();
    if (!accepted || name.isEmpty()) {
        return;
    }
    StructuralTemplate entry = currentTemplate();
    entry.name = name;
    const auto existing = std::find_if(templateList_.begin() + builtinCount_, templateList_.end(),
                                       [&](const StructuralTemplate& saved) { return saved.name == name; });
    const int index = existing != templateList_.end() ? static_cast<int>(existing - templateList_.begin())
                                                      : static_cast<int>(templateList_.size());
    if (existing != templateList_.end()) {
        *existing = entry;
    } else {
        templateList_.append(entry);
    }
    openSettings()->setValue(QLatin1StringView(kTemplatesKey), saveStructuralTemplates(templateList_.mid(builtinCount_)));
    populateTemplates();
    templates_->setCurrentIndex(templates_->findData(index));
}

void StructuralSearchDialog::deleteTemplate() {
    const QVariant current = templates_->currentData();
    if (!current.isValid() || current.toInt() < builtinCount_ || current.toInt() >= templateList_.size()) {
        return;
    }
    templateList_.removeAt(current.toInt());
    openSettings()->setValue(QLatin1StringView(kTemplatesKey), saveStructuralTemplates(templateList_.mid(builtinCount_)));
    populateTemplates();
}

StructuralTemplate StructuralSearchDialog::currentTemplate() const {
    return {QString(), search_->toPlainText(), replacement_->toPlainText(), tableVariables(), target_->currentData().toString()};
}

QList<StructuralVariable> StructuralSearchDialog::tableVariables() const {
    QList<StructuralVariable> variables;
    for (int row = 0; row < variables_->rowCount(); ++row) {
        const auto* minimum = qobject_cast<const QSpinBox*>(variables_->cellWidget(row, MinColumn));
        const auto* maximum = qobject_cast<const QSpinBox*>(variables_->cellWidget(row, MaxColumn));
        const QTableWidgetItem* name = variables_->item(row, NameColumn);
        const QTableWidgetItem* regex = variables_->item(row, TextColumn);
        const QTableWidgetItem* invert = variables_->item(row, InvertColumn);
        if (name == nullptr || regex == nullptr || invert == nullptr || minimum == nullptr || maximum == nullptr) {
            continue;
        }
        variables.append({name->data(Qt::UserRole).toString(), regex->text(), invert->checkState() == Qt::Checked, minimum->value(), maximum->value()});
    }
    return variables;
}

void StructuralSearchDialog::setTableVariables(const QList<StructuralVariable>& variables) {
    variables_->setRowCount(0);
    variables_->setRowCount(static_cast<int>(variables.size()));
    for (int row = 0; row < variables_->rowCount(); ++row) {
        const StructuralVariable& variable = variables.at(row);
        auto* name = new QTableWidgetItem(QStringLiteral("$%1$").arg(variable.name));
        name->setData(Qt::UserRole, variable.name);
        name->setFlags(Qt::ItemIsEnabled);
        variables_->setItem(row, NameColumn, name);
        variables_->setItem(row, TextColumn, new QTableWidgetItem(variable.regex));
        auto* invert = new QTableWidgetItem;
        invert->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        invert->setCheckState(variable.invert ? Qt::Checked : Qt::Unchecked);
        variables_->setItem(row, InvertColumn, invert);
        variables_->setCellWidget(row, MinColumn, countBox(variable.name, variable.minCount, false));
        variables_->setCellWidget(row, MaxColumn, countBox(variable.name, variable.maxCount, true));
    }
}

QWidget* StructuralSearchDialog::countBox(const QString& name, int value, bool maximum) {
    auto* box = new QSpinBox(variables_);
    // 最大值的最小值 -1 顯示成「無限」/ The maximum's lowest value, -1, reads as unlimited.
    box->setRange(maximum ? StructuralVariable::kUnlimited : 0, kMaxCount);
    if (maximum) {
        box->setSpecialValueText(tr("Unlimited"));
    }
    box->setValue(value);
    connect(box, &QSpinBox::valueChanged, this, [this, name] { editedCounts_.insert(name); });
    return box;
}

void StructuralSearchDialog::refreshVariables() {
    const QString search = search_->toPlainText();
    const QList<StructuralVariable> current = tableVariables();
    QList<StructuralVariable> next;
    for (StructuralVariable variable : defaultStructuralVariables(search)) {
        const auto old = std::find_if(current.cbegin(), current.cend(),
                                      [&](const StructuralVariable& row) { return row.name == variable.name; });
        if (old != current.cend()) {
            const StructuralVariable fallback = variable;
            variable = *old;
            // 使用者沒改過的次數跟著範本更新 / Counts the user never changed follow the template.
            if (!editedCounts_.contains(variable.name)) {
                variable.minCount = fallback.minCount;
                variable.maxCount = fallback.maxCount;
            }
        }
        next.append(variable);
    }
    if (next != current) {
        setTableVariables(next);
    }
    refreshTargets(structuralVariableNames(search));
}

void StructuralSearchDialog::refreshTargets(const QStringList& names) {
    QStringList present;
    for (int i = 1; i < target_->count(); ++i) {
        present.append(target_->itemData(i).toString());
    }
    if (target_->count() > 0 && present == names) {
        return;
    }
    const QString current = target_->currentData().toString();
    const QSignalBlocker blocker(target_);
    target_->clear();
    target_->addItem(tr("Complete match"), QString());
    for (const QString& name : names) {
        target_->addItem(QStringLiteral("$%1$").arg(name), name);
    }
    target_->setCurrentIndex(std::max(0, target_->findData(current)));
}

void StructuralSearchDialog::startSearch() {
    if (replaceJob_ != nullptr) {
        return;
    }
    cancelSearch();
    clearResults();
    refresh_->stop();
    refreshVariables();
    StructuralTemplate spec = currentTemplate();
    openSettings()->setValue(QLatin1StringView(kLastTemplateKey), saveStructuralTemplates({spec}));
    if (!replaceMode_) {
        spec.replacement.clear();
    }
    QString error;
    const auto search = StructuralSearch::compile(spec, &error);
    if (!search) {
        status_->setText(error);
        return;
    }
    snapshots_.clear();
    jobs_.clear();
    const int scope = scope_->currentIndex();
    if (!(scope == Project ? collectProjectJobs() : collectEditorJob(scope == Selection))) {
        return;
    }
    searchedReplacing_ = replaceMode_;
    searchedScope_ = scope;
    cancel_ = std::make_shared<std::atomic_bool>(false);
    watcher_ = new QFutureWatcher<QList<StructuralFileHits>>(this);
    BackgroundTasks::instance().watch(watcher_, tr("Structural Search"), [this, job = watcher_] {
        if (watcher_ == job) {
            cancelSearch();
            status_->setText(tr("Search cancelled"));
        }
    });
    connect(watcher_, &QFutureWatcherBase::finished, this, &StructuralSearchDialog::onSearchFinished);
    status_->setText(tr("Searching…"));
    watcher_->setFuture(QtConcurrent::run(
        [matcher = *search, jobs = jobs_, replace = replaceMode_, flag = cancel_](QPromise<QList<StructuralFileHits>>& promise) {
            searchFiles(promise, matcher, jobs, replace, *flag);
        }));
}

bool StructuralSearchDialog::collectEditorJob(bool selection) {
    CodeEditor* editor = hooks_.currentEditor ? hooks_.currentEditor() : nullptr;
    if (editor == nullptr) {
        status_->setText(tr("Open a Python file first."));
        return false;
    }
    if (editor->languageId() != QStringLiteral("python")) {
        status_->setText(tr("The current file is not a Python file."));
        return false;
    }
    StructuralFileJob job{editor->filePath(), editor->currentText(), 0, 0, -1};
    if (selection) {
        const QTextCursor cursor = editor->textCursor();
        if (!cursor.hasSelection()) {
            status_->setText(tr("Select the code to search in first."));
            return false;
        }
        job.start = cursor.selectionStart();
        job.end = cursor.selectionEnd();
    }
    snapshots_.append({editor, editor->textRevision()});
    jobs_.append(job);
    return true;
}

// 檔案清單來自 FileIndex，已經排除了專案的排除資料夾，和 Find in Files 相同
// The file list comes from FileIndex, which already skips the project's excluded folders, as Find in Files does.
bool StructuralSearchDialog::collectProjectJobs() {
    if (index_ == nullptr || index_->root().isEmpty()) {
        status_->setText(tr("Open a project first."));
        return false;
    }
    if (!index_->isReady()) {
        if (!index_->isIndexing()) {
            index_->refresh();
        }
        waitingForIndex_ = true;
        status_->setText(tr("Indexing files…"));
        return false;
    }
    QHash<QString, CodeEditor*> open;
    for (CodeEditor* editor : hooks_.editors ? hooks_.editors() : QList<CodeEditor*>()) {
        if (!editor->filePath().isEmpty()) {
            open.insert(pathKey(editor->filePath()), editor);
        }
    }
    const QDir root(index_->root());
    for (const QString& relative : index_->files()) {
        if (!isPythonFile(relative)) {
            continue;
        }
        const QString path = QDir::cleanPath(root.filePath(relative));
        CodeEditor* editor = open.value(pathKey(path));
        if (editor == nullptr) {
            jobs_.append({path, QString(), -1, 0, -1});
            continue;
        }
        // 開著的檔案比對編輯器裡（可能未存檔）的內容 / Open files are matched in their (possibly unsaved) buffers.
        jobs_.append({path, editor->currentText(), static_cast<int>(snapshots_.size()), 0, -1});
        snapshots_.append({editor, editor->textRevision()});
    }
    if (jobs_.isEmpty()) {
        status_->setText(tr("The project has no Python files."));
        return false;
    }
    return true;
}

void StructuralSearchDialog::onSearchFinished() {
    const QFuture<QList<StructuralFileHits>> future = watcher_->future();
    found_ = future.resultCount() > 0 ? future.result() : QList<StructuralFileHits>();
    watcher_->deleteLater();
    watcher_ = nullptr;
    int count = 0;
    for (const StructuralFileHits& file : std::as_const(found_)) {
        count += static_cast<int>(file.hits.size());
    }
    truncated_ = count >= kMaxResults;
    showResults();
    if (count == 0) {
        status_->setText(tr("No matches"));
    } else if (truncated_) {
        status_->setText(tr("Stopped at %1 matches").arg(count));
    } else {
        status_->setText(tr("%1 matches in %2 files").arg(count).arg(found_.size()));
    }
    replaceSelected_->setEnabled(searchedReplacing_ && count > 0);
    replaceAll_->setEnabled(searchedReplacing_ && count > 0);
}

void StructuralSearchDialog::showResults() {
    results_->clear();
    results_->setColumnHidden(ReplacementColumn, !searchedReplacing_);
    const QString root = index_ != nullptr ? index_->root() : QString();
    for (int f = 0; f < found_.size(); ++f) {
        const StructuralFileHits& file = found_.at(f);
        QString label = file.path.isEmpty() ? tr("Current file") : QDir::toNativeSeparators(file.path);
        if (!root.isEmpty() && pathKey(file.path).startsWith(pathKey(root) + u'/')) {
            label = QDir::toNativeSeparators(QDir(root).relativeFilePath(file.path));
        }
        auto* fileItem = new QTreeWidgetItem(results_, {tr("%1 (%2)").arg(label).arg(file.hits.size())});
        fileItem->setData(MatchColumn, kFileRole, f);
        fileItem->setData(MatchColumn, kHitRole, -1);
        for (int h = 0; h < file.hits.size(); ++h) {
            const StructuralHit& hit = file.hits.at(h);
            const QString where = QStringLiteral("%1:%2").arg(hit.range.start.line + 1).arg(hit.range.start.character + 1);
            auto* item = new QTreeWidgetItem(fileItem, {where + QStringLiteral("  ") + hit.text, previewOf(hit.replacement)});
            item->setToolTip(ReplacementColumn, hit.replacement);
            item->setData(MatchColumn, kFileRole, f);
            item->setData(MatchColumn, kHitRole, h);
        }
    }
    results_->expandAll();
}

void StructuralSearchDialog::openHit(const QTreeWidgetItem* item) {
    const int f = item->data(MatchColumn, kFileRole).toInt();
    const int h = item->data(MatchColumn, kHitRole).toInt();
    if (h < 0 || f < 0 || f >= found_.size() || h >= found_.at(f).hits.size()) {
        return;
    }
    const StructuralFileHits& file = found_.at(f);
    const LspPosition start = file.hits.at(h).range.start;
    // 沒有檔名的分頁直接在它的編輯器裡跳 / An untitled tab is reached through its own editor.
    if (file.path.isEmpty()) {
        if (CodeEditor* editor = file.snapshot >= 0 ? snapshots_.at(file.snapshot).editor.data() : nullptr) {
            editor->goTo(start);
            editor->setFocus();
        }
        return;
    }
    if (hooks_.openLocation) {
        hooks_.openLocation(file.path, start.line, start.character);
    }
}

void StructuralSearchDialog::cancelSearch() {
    waitingForIndex_ = false;
    if (cancel_) {
        cancel_->store(true);
    }
    if (watcher_ != nullptr) {
        watcher_->disconnect(this);
        watcher_->cancel();
        watcher_->deleteLater();
        watcher_ = nullptr;
    }
}

void StructuralSearchDialog::clearResults() {
    found_.clear();
    truncated_ = false;
    searchedReplacing_ = replaceMode_;
    results_->clear();
    replaceSelected_->setEnabled(false);
    replaceAll_->setEnabled(false);
}

// 搜尋後改過的編輯器、或後來才開啟的磁碟檔，位置都可能不對了
// An editor edited after the search, or a disk file opened since, may no longer have the same positions.
bool StructuralSearchDialog::resultsAreCurrent() const {
    for (const StructuralFileHits& file : found_) {
        if (file.snapshot >= 0) {
            const Snapshot& snapshot = snapshots_.at(file.snapshot);
            if (snapshot.editor.isNull() || snapshot.editor->textRevision() != snapshot.revision) {
                return false;
            }
        } else if (hooks_.editorForPath && hooks_.editorForPath(file.path) != nullptr) {
            return false;
        }
    }
    return true;
}

void StructuralSearchDialog::replaceHits(bool all) {
    if (replaceJob_ != nullptr || watcher_ != nullptr || found_.isEmpty() || !searchedReplacing_) {
        return;
    }
    if (!resultsAreCurrent()) {
        status_->setText(tr("The files changed after the search. Search again."));
        return;
    }
    QHash<int, QSet<int>> chosen;
    for (const QTreeWidgetItem* item : results_->selectedItems()) {
        chosen[item->data(MatchColumn, kFileRole).toInt()].insert(item->data(MatchColumn, kHitRole).toInt());
    }
    WorkspaceEdits edits;
    for (int f = 0; f < found_.size(); ++f) {
        const QSet<int> picked = chosen.value(f);
        for (int h = 0; h < found_.at(f).hits.size(); ++h) {
            if (all || picked.contains(-1) || picked.contains(h)) {
                const StructuralHit& hit = found_.at(f).hits.at(h);
                edits[found_.at(f).path].append({hit.range, hit.replacement, -1});
            }
        }
    }
    if (edits.isEmpty()) {
        status_->setText(tr("Select the matches to replace."));
        return;
    }
    if (searchedScope_ != Project) {
        replaceInEditor(edits);
        return;
    }
    replaceJob_ = new ReplaceJob(this);
    connect(replaceJob_, &ReplaceJob::finished, this, &StructuralSearchDialog::onReplaced);
    if (hooks_.written) {
        connect(replaceJob_, &ReplaceJob::written, this, hooks_.written);
    }
    replaceSelected_->setEnabled(false);
    replaceAll_->setEnabled(false);
    status_->setText(tr("Replacing…"));
    replaceJob_->startWorkspace(edits, hooks_.editors ? hooks_.editors() : QList<CodeEditor*>(), hooks_.editorForPath);
}

// 目前檔案或選取範圍：直接在編輯器裡套用，整批是一個復原步驟
// Current file or selection: applied in the editor directly, the whole batch as one undo step.
void StructuralSearchDialog::replaceInEditor(const WorkspaceEdits& edits) {
    CodeEditor* editor = snapshots_.isEmpty() ? nullptr : snapshots_.first().editor.data();
    if (editor == nullptr || editor->isReadOnly()) {
        status_->setText(tr("The file cannot be edited."));
        return;
    }
    QList<LspTextEdit> all;
    for (const QList<LspTextEdit>& fileEdits : edits) {
        all.append(fileEdits);
    }
    editor->applyTextEdits(all);
    clearResults();
    status_->setText(tr("Replaced %1 matches").arg(all.size()));
}

void StructuralSearchDialog::onReplaced(int files, const QStringList& skipped, bool cancelled) {
    replaceJob_->deleteLater();
    replaceJob_ = nullptr;
    clearResults();
    QString message = cancelled ? tr("Replacement cancelled") : tr("Replaced in %1 files").arg(files);
    if (!skipped.isEmpty()) {
        message += QStringLiteral(" ") + tr("(%1 files skipped because they changed)").arg(skipped.size());
    }
    status_->setText(message);
}

}  // namespace je
