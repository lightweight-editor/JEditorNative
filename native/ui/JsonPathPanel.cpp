#include "ui/JsonPathPanel.h"
#include "ui/ItemViewKeys.h"

#include "core/BackgroundTasks.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/EditorSplit.h"
#include "ui/MarkdownPane.h"
#include "ui/UiMetrics.h"

#include <QAbstractTableModel>
#include <QApplication>
#include <QClipboard>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QTableView>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kInlineCopyLimit = 64 * 1024;
constexpr int kMargin = 6;
constexpr int kLineColumnWidth = 80;
constexpr int kTypeColumnWidth = 94;

QString typeLabel(JsonPathType type) {
    switch (type) {
    case JsonPathType::Object: return QStringLiteral("object");
    case JsonPathType::Array: return QStringLiteral("array");
    case JsonPathType::String: return QStringLiteral("string");
    case JsonPathType::Number: return QStringLiteral("number");
    case JsonPathType::Boolean: return QStringLiteral("boolean");
    case JsonPathType::Null: return QStringLiteral("null");
    }
    return {};
}

QToolButton* exampleMenu(QLineEdit* query, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setObjectName(QStringLiteral("jsonPathExamples"));
    button->setText(JsonPathPanel::tr("Examples"));
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(button);
    for (const auto& example : {QStringLiteral("$..name"), QStringLiteral("$.items[*]"), QStringLiteral("$.items[-1]"),
                                QStringLiteral("$.items[0:10:2]"), QStringLiteral("$['first.name','last.name']"),
                                QStringLiteral("$.items[?(@.price < 12 && @.active == true)]")}) {
        auto* action = menu->addAction(QString(example).replace(u'&', QStringLiteral("&&")));
        QObject::connect(action, &QAction::triggered, query, [query, example] {
            query->setText(example);
            query->setFocus();
        });
    }
    button->setMenu(menu);
    return button;
}

}  // namespace

class JsonPathTable final : public QAbstractTableModel {
public:
    enum Column { Line, Path, Type, Value, ColumnCount };

    explicit JsonPathTable(QObject* parent) : QAbstractTableModel(parent) {}

    void replace(QList<JsonPathMatch> rows) {
        if (rows_.isEmpty() && rows.isEmpty()) {
            return;
        }
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
    }

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(rows_.size());
    }

    int columnCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : ColumnCount;
    }

    const JsonPathMatch* match(int row) const {
        return row >= 0 && row < rowCount() ? &rows_.at(row) : nullptr;
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return {};
        }
        switch (section) {
        case Line: return JsonPathPanel::tr("Line");
        case Path: return JsonPathPanel::tr("Path");
        case Type: return JsonPathPanel::tr("Type");
        case Value: return JsonPathPanel::tr("Value");
        default: return {};
        }
    }

    QVariant data(const QModelIndex& index, int role) const override {
        const auto* row = match(index.row());
        if (!row || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) {
            return {};
        }
        switch (index.column()) {
        case Line: return row->line;
        case Path: return row->path;
        case Type: return typeLabel(row->type);
        case Value: return row->preview;
        default: return {};
        }
    }

private:
    QList<JsonPathMatch> rows_;
};

struct JsonPathPanel::Input {
    QString text;
    QString expression;
    QString language;
    QString file;
    int revision = 0;
    std::atomic_bool cancelled{false};
};

JsonPathPanel::JsonPathPanel(QWidget* parent)
    : QWidget(parent), model_(new JsonPathTable(this)), query_(new QLineEdit(QStringLiteral("$"), this)),
      table_(new QTableView(this)), status_(new QLabel(this)), run_(new QPushButton(tr("Evaluate"), this)),
      stop_(new QPushButton(tr("Stop"), this)), copyPath_(new QPushButton(tr("Copy Path"), this)),
      copyValue_(new QPushButton(tr("Copy Value"), this)), errorButton_(new QPushButton(tr("Go to Error"), this)) {
    setObjectName(QStringLiteral("jsonPathPanel"));
    setFocusProxy(query_);
    query_->setObjectName(QStringLiteral("jsonPathQuery"));
    query_->setAccessibleName(tr("JSONPath query"));
    query_->setClearButtonEnabled(true);
    query_->setPlaceholderText(QStringLiteral("$.items[?(@.price < 12 && @.active == true)]"));
    query_->setToolTip(tr("Use $ for the document, * for all children and .. for descendants."));
    run_->setObjectName(QStringLiteral("jsonPathRun"));
    stop_->setObjectName(QStringLiteral("jsonPathStop"));
    copyPath_->setObjectName(QStringLiteral("jsonPathCopyPath"));
    copyValue_->setObjectName(QStringLiteral("jsonPathCopyValue"));
    errorButton_->setObjectName(QStringLiteral("jsonPathError"));
    status_->setObjectName(QStringLiteral("jsonPathStatus"));
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    auto* layout = new QVBoxLayout(this);
    const int margin = scaled(kMargin);
    layout->setContentsMargins(margin, margin, margin, margin);
    auto* actions = new QHBoxLayout();
    actions->addWidget(query_, 1);
    actions->addWidget(exampleMenu(query_, this));
    actions->addWidget(run_);
    actions->addWidget(stop_);
    layout->addLayout(actions);
    configureTable();
    layout->addWidget(table_, 1);
    auto* footer = new QHBoxLayout();
    footer->addWidget(status_, 1);
    footer->addWidget(errorButton_);
    footer->addWidget(copyPath_);
    footer->addWidget(copyValue_);
    layout->addLayout(footer);
    connectActions();
    invalidate();
}

JsonPathPanel::~JsonPathPanel() {
    if (input_) {
        input_->cancelled.store(true);
    }
}

void JsonPathPanel::configureTable() {
    table_->setObjectName(QStringLiteral("jsonPathResults"));
    table_->setAccessibleName(tr("JSONPath results"));
    table_->setModel(model_);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(false);
    table_->setShowGrid(false);
    table_->setAlternatingRowColors(true);
    table_->setTextElideMode(Qt::ElideMiddle);
    table_->verticalHeader()->hide();
    auto* header = table_->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Stretch);
    header->setSectionResizeMode(JsonPathTable::Line, QHeaderView::Fixed);
    header->setSectionResizeMode(JsonPathTable::Type, QHeaderView::Fixed);
    table_->setColumnWidth(JsonPathTable::Line, scaled(kLineColumnWidth));
    table_->setColumnWidth(JsonPathTable::Type, scaled(kTypeColumnWidth));
}

void JsonPathPanel::connectActions() {
    connect(query_, &QLineEdit::textChanged, this, &JsonPathPanel::invalidate);
    connect(query_, &QLineEdit::returnPressed, this, &JsonPathPanel::evaluate);
    connect(run_, &QPushButton::clicked, this, &JsonPathPanel::evaluate);
    connect(stop_, &QPushButton::clicked, this, &JsonPathPanel::invalidate);
    connect(copyPath_, &QPushButton::clicked, this, [this] { copy(true); });
    connect(copyValue_, &QPushButton::clicked, this, [this] { copy(false); });
    connect(errorButton_, &QPushButton::clicked, this, &JsonPathPanel::showError);
    const auto reveal = [this](const QModelIndex& index) { jump(index.row()); };
    connect(table_, &QTableView::clicked, this, reveal);
    activateOnReturn(table_);
    connect(table_, &QTableView::activated, this, reveal);
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, &JsonPathPanel::updateActions);
    new QShortcut(QKeySequence(Qt::Key_Down), query_, [this] {
        if (model_->rowCount() > 0) {
            table_->setFocus();
        }
    }, Qt::WidgetShortcut);
}

void JsonPathPanel::focusQuery() {
    query_->setFocus(Qt::ShortcutFocusReason);
    query_->selectAll();
}

void JsonPathPanel::followEditors(QTabWidget* tabs, EditorSplitGroups* split, std::function<CodeEditor*()> active) {
    // 抬到編輯區的面板保留原文件。來源選擇由視窗負責，連線也隨視窗一起結束。
    // A lifted panel keeps its document. Bind to the lifetime of the window that resolves the active editor.
    const auto follow = [tabs, split, page = QPointer<JsonPathPanel>(this), active = std::move(active)] {
        if (page && (tabs->currentWidget() != page || split->activeView())) {
            page->setEditor(active());
        }
    };
    connect(tabs, &QTabWidget::currentChanged, tabs->window(), follow);
    connect(split, &EditorSplitGroups::activeChanged, tabs->window(), follow);
    connect(this, &JsonPathPanel::revealRequested, tabs, [tabs](CodeEditor* source) {
        if (source && !source->isSecondaryView()) {
            tabs->setCurrentWidget(MarkdownPane::pageFor(source));
        }
    });
    follow();
}

void JsonPathPanel::setEditor(CodeEditor* editor) {
    if (editor && editor_ == editor) {
        return;
    }
    for (const auto& connection : std::as_const(subscriptions_)) {
        disconnect(connection);
    }
    subscriptions_.clear();
    editor_ = editor;
    if (editor) {
        // 分割檢視的路徑和語言來自主要編輯器，另存新檔只會由主要編輯器發出 saved。
        // A split inherits its path and language. Only the primary emits saved after Save As.
        auto* source = editor->isSecondaryView() ? editor->primaryEditor() : editor;
        const auto clear = &JsonPathPanel::invalidate;
        const auto detach = [this] { setEditor(nullptr); };
        subscriptions_ = {
            connect(editor, &QObject::destroyed, this, detach),
            connect(source, &CodeEditor::pathChanged, this, clear),
            connect(source, &CodeEditor::languageChanged, this, clear),
            connect(source, &CodeEditor::largeFileModeEntered, this, clear),
            connect(source, &CodeEditor::fileLoaded, this, clear),
            connect(source, &CodeEditor::saved, this, [this] {
                if (!current()) {
                    invalidate();
                }
            }),
            connect(editor->mirror(), &DocumentMirror::changed, this, clear),
            connect(editor->mirror(), &DocumentMirror::reset, this, clear),
        };
        if (source != editor) {
            subscriptions_.append(connect(source, &QObject::destroyed, this, detach));
        }
    }
    invalidate();
}

bool JsonPathPanel::available() const {
    return editor_ && !editor_->isLoading() && !editor_->isPaged()
           && (editor_->languageId() == "json" || editor_->languageId() == "jsonc");
}

bool JsonPathPanel::current() const {
    return input_ && !input_->cancelled.load() && available() && editor_->textRevision() == input_->revision
           && editor_->filePath() == input_->file && editor_->languageId() == input_->language && query_->text() == input_->expression;
}

void JsonPathPanel::invalidate() {
    if (input_) {
        input_->cancelled.store(true);
        input_.reset();
    }
    if (task_) {
        task_->deleteLater();
        task_ = nullptr;
    }
    model_->replace({});
    error_ = {};
    if (editor_ && (editor_->isLoading() || editor_->isPaged())) {
        status_->setText(tr("JSONPath requires the complete document."));
    } else if (available()) {
        status_->setText(tr("Press Enter to query %1.").arg(editor_->displayName()));
    } else {
        status_->setText(tr("Open a JSON or JSONC document to query it."));
    }
    updateActions();
}

void JsonPathPanel::updateActions() {
    run_->setEnabled(available() && !task_ && !query_->text().trimmed().isEmpty());
    stop_->setEnabled(task_ != nullptr);
    const bool selectedRow = !task_ && selected();
    copyPath_->setEnabled(selectedRow);
    copyValue_->setEnabled(selectedRow);
    errorButton_->setVisible(!error_.message.isEmpty());
}

template<class Result, class Work, class Receive>
void JsonPathPanel::start(const QString& title, Work work, Receive receive) {
    auto* watcher = new QFutureWatcher<Result>(this);
    task_ = watcher;
    updateActions();
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, receive] {
        watcher->deleteLater();
        if (task_ != watcher) {
            return;
        }
        task_ = nullptr;
        if (!current()) {
            invalidate();
            return;
        }
        // 結果只保留位置。放掉快照的共用字串，下一次編輯就不必複製整份文件。
        // Results retain offsets only. Drop the shared string to avoid a whole-buffer detach on the next edit.
        input_->text.clear();
        receive(watcher->future().takeResult());
        updateActions();
    });
    BackgroundTasks::instance().watch(watcher, title, [this, watcher] {
        if (task_ == watcher) {
            invalidate();
        }
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

void JsonPathPanel::evaluate() {
    if (!run_->isEnabled()) {
        return;
    }
    invalidate();
    input_ = std::make_shared<Input>();
    input_->text = editor_->currentText();
    input_->revision = editor_->textRevision();
    input_->expression = query_->text();
    input_->language = editor_->languageId();
    input_->file = editor_->filePath();
    const QString title = tr("Evaluating JSONPath…");
    status_->setText(title);
    // 排隊時只持有弱參照。取消的舊查詢不會保留整份文件，也不會阻擋新查詢。
    // A queued job holds a weak reference so superseded queries release their document snapshots immediately.
    start<JsonPathResult>(title, [pending = std::weak_ptr(input_)] {
        if (const auto input = pending.lock()) {
            return evaluateJsonPath(input->text, input->expression, input->language == "jsonc", input->cancelled);
        }
        return JsonPathResult{};
    }, [this](JsonPathResult result) { display(std::move(result)); });
}

void JsonPathPanel::display(JsonPathResult result) {
    if (!result.ok()) {
        error_ = std::move(result.error);
        status_->setText(error_.message);
        return;
    }
    model_->replace(std::move(result.matches));
    if (model_->rowCount() == 0) {
        status_->setText(tr("No matches in %1.").arg(editor_->displayName()));
        return;
    }
    table_->setCurrentIndex(model_->index(0, 0));
    table_->scrollToTop();
    const auto file = editor_->displayName();
    status_->setText(model_->rowCount() == 1 ? tr("%1 — 1 match").arg(file)
                                             : tr("%1 — %2 matches").arg(file, QString::number(model_->rowCount())));
}

void JsonPathPanel::showError() {
    if (!current() || error_.message.isEmpty()) {
        return;
    }
    const int offset = error_.offset;
    if (error_.source == JsonPathError::Source::Expression) {
        query_->setFocus();
        query_->setCursorPosition(offset);
    } else {
        navigate(offset, std::min(offset + 1, static_cast<int>(editor_->currentText().size())));
    }
}

void JsonPathPanel::navigate(int start, int end) {
    const QPointer<CodeEditor> editor = editor_;
    const auto source = input_;
    emit revealRequested(editor);
    // 抬到編輯區的工具要先切回來源分頁，切換期間可能已關閉或改變文件。
    // Revealing a lifted tool's source may switch tabs. Recheck the binding after the switch.
    if (!current() || editor != editor_ || source != input_) {
        return;
    }
    QTextCursor cursor(editor->document());
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    editor->centerCursor();
    editor->setFocus();
}

void JsonPathPanel::jump(int row) {
    if (const auto* match = model_->match(row); match && current()) {
        navigate(match->start, match->end);
    }
}

const JsonPathMatch* JsonPathPanel::selected() const {
    return current() ? model_->match(table_->currentIndex().row()) : nullptr;
}

void JsonPathPanel::copy(bool path) {
    const auto* match = selected();
    if (!match || task_) {
        return;
    }
    const int length = match->end - match->start;
    if (path || length <= kInlineCopyLimit) {
        QApplication::clipboard()->setText(path ? match->path : editor_->currentText().mid(match->start, length));
        return;
    }
    input_->text = editor_->currentText();
    start<QString>(tr("Copying JSON value…"), [pending = std::weak_ptr(input_), from = match->start, length] {
        const auto input = pending.lock();
        return input && !input->cancelled.load() ? input->text.mid(from, length) : QString();
    }, [](const QString& text) { QApplication::clipboard()->setText(text); });
}

}  // namespace je
