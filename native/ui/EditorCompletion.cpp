#include "ui/EditorLsp.h"

#include "core/BackgroundTasks.h"
#include "core/LspClient.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/UiMetrics.h"

#include <QAbstractItemView>
#include <QAbstractListModel>
#include <QCompleter>
#include <QFocusEvent>
#include <QFutureWatcher>
#include <QKeyEvent>
#include <QTimer>
#include <QtConcurrentRun>

#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kAutoCompleteDelayMs = 150;
constexpr int kReportDelayMs = 250;
constexpr int kPopupWidth = 520;
constexpr int kPopupRows = 12;
constexpr int kMaxPrefix = 1024;
constexpr int kDetailLength = 60;
constexpr int kLogFieldLength = 72;
constexpr int kEntryIndexRole = Qt::UserRole + 1;
constexpr int kFilterRole = Qt::UserRole + 2;

bool identifierChar(QChar ch) {
    return ch.isLetterOrNumber() || ch == u'_';
}

// 即使整行是極長的識別字，鍵盤事件也只讀取有限的前綴。
// Limit work in the key event even on a single, very long identifier.
int prefixStart(const QString& text, int position) {
    if (position < 0 || position > text.size()) {
        return -1;
    }
    int start = position;
    while (start > 0 && identifierChar(text.at(start - 1))) {
        if (position - start >= kMaxPrefix) {
            return -1;
        }
        --start;
    }
    return start;
}

QString logField(const QString& value) {
    QString result = value.left(kLogFieldLength);
    for (QChar& ch : result) {
        if (ch.isSpace() || ch.category() == QChar::Other_Control || ch.category() == QChar::Other_Format) {
            ch = u' ';
        }
    }
    if (result.size() < value.size()) {
        if (result.back().isHighSurrogate()) {
            result.chop(1);
        }
        result += u'…';
    }
    return result;
}

struct RankedCompletions {
    QList<CompletionEntry> rows;
    QString weights;
};

struct RankingWork {
    QJsonValue reply;
    std::atomic_bool cancelled{false};
};

RankedCompletions rank(std::weak_ptr<RankingWork> pending, const QString& prefix) {
    const auto work = pending.lock();
    if (!work) {
        return {};
    }
    // 只有背景工作會讀取回覆。排隊時被取消的工作只留下 weak_ptr，不保留整包 JSON。
    // Only the worker consumes the reply. Cancelled queued work retains a weak_ptr, not the JSON payload.
    const QJsonValue reply = std::move(work->reply);
    RankedCompletions results;
    results.rows = parseCompletions(reply, prefix, &work->cancelled);
    int row = 0;
    for (const auto& entry : std::as_const(results.rows)) {
        if (work->cancelled.load(std::memory_order_relaxed)) {
            return {};
        }
        // 僅記錄影響篩選、排序的欄位，省略文件內容、說明和插入文字。
        // Record ranking inputs only. Omit document contents, documentation and insertion text.
        results.weights += QStringLiteral("[completion] rank=%1 sortText=%2 source=%3 label=%4 filterText=%5 matchAt=%6 kind=%7\n")
                               .arg(QString::number(++row), logField(entry.sortText), QString::number(entry.sourceIndex),
                                    logField(entry.label), logField(entry.filterText),
                                    QString::number(entry.filterText.indexOf(prefix, 0, Qt::CaseInsensitive)), QString::number(entry.kind));
    }
    return results;
}

// 每次查詢獨享連線的生命週期。重打、移動或關閉編輯器都會同時取消伺服器與本機工作。
// A query owns its connections. Typing, moving or closing cancels both the server request and local work.
struct Lookup final : QObject {
    Lookup(LspClient* server, CodeEditor* editor, int from, int caret)
        : client(server), revision(editor->textRevision()), start(from), position(caret),
          prefix(editor->currentText().mid(from, caret - from)) {}

    ~Lookup() override {
        work->cancelled.store(true);
        if (client && request >= 0) {
            client->cancelRequest(request);
        }
    }

    QPointer<LspClient> client;
    int revision;
    int start;
    int position;
    QString prefix;
    int request = -1;
    std::shared_ptr<RankingWork> work = std::make_shared<RankingWork>();
};

}  // namespace

class EditorLsp::Completion final : public QAbstractListModel {
public:
    explicit Completion(EditorLsp* link);
    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(results_.rows.size());
    }
    QVariant data(const QModelIndex& index, int role) const override;
    void request(bool explicitRequest, const QString& trigger = {});
    QString weights() const {
        return current() && chooser_->popup()->isVisible() ? results_.weights : QString();
    }

private:
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool current() const;
    void cancel();
    void typed(const QString& text);
    void rankReply(const QJsonValue& result);
    void show(RankedCompletions results);
    void insert(const QModelIndex& index);

    EditorLsp* link_;
    CodeEditor* editor_;
    QCompleter* chooser_;
    QTimer automatic_;
    std::unique_ptr<Lookup> lookup_;
    RankedCompletions results_;
};

EditorLsp::Completion::Completion(EditorLsp* link)
    : QAbstractListModel(link), link_(link), editor_(link->editor_), chooser_(new QCompleter(this, this)) {
    chooser_->setWidget(editor_);
    chooser_->setCompletionRole(kFilterRole);
    chooser_->setMaxVisibleItems(kPopupRows);
    chooser_->popup()->setFont(editor_->font());
    chooser_->popup()->installEventFilter(this);
    editor_->setCompleter(chooser_);
    editor_->installEventFilter(this);
    connect(chooser_, qOverload<const QModelIndex&>(&QCompleter::activated), this, &Completion::insert);

    automatic_.setSingleShot(true);
    automatic_.setInterval(kAutoCompleteDelayMs);
    connect(&automatic_, &QTimer::timeout, this, [this] { request(false); });
    connect(editor_, &CodeEditor::typed, this, &Completion::typed);
    connect(editor_, &CodeEditor::completionShortcut, this, [this] { request(true); });
    connect(editor_, &CodeEditor::cursorPositionChanged, this, &Completion::cancel);
    connect(editor_, &CodeEditor::selectionChanged, this, &Completion::cancel);
    connect(editor_, &CodeEditor::languageChanged, this, &Completion::cancel);
    connect(editor_, &CodeEditor::pathChanged, this, &Completion::cancel);
    connect(editor_, &CodeEditor::largeFileModeEntered, this, &Completion::cancel);
    connect(editor_->mirror(), &DocumentMirror::changed, this, &Completion::cancel);
    connect(editor_->mirror(), &DocumentMirror::reset, this, &Completion::cancel);
}

QVariant EditorLsp::Completion::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= rowCount()) {
        return {};
    }
    const auto& entry = results_.rows.at(index.row());
    switch (role) {
    case Qt::DisplayRole: {
        QString display = completionKindMarker(entry.kind) + QStringLiteral("  ") + entry.label;
        if (!entry.detail.isEmpty()) {
            display += QStringLiteral("   ") + entry.detail.left(kDetailLength);
        }
        return display;
    }
    case Qt::ToolTipRole:
        return entry.detail;
    case kEntryIndexRole:
        return index.row();
    case kFilterRole:
    case Qt::EditRole:
        return entry.filterText;
    default:
        return {};
    }
}

bool EditorLsp::Completion::eventFilter(QObject* watched, QEvent* event) {
    const auto type = event->type();
    if (watched == editor_) {
        if (type == QEvent::Hide || type == QEvent::ReadOnlyChange || type == QEvent::EnabledChange
            || (type == QEvent::FocusOut && static_cast<QFocusEvent*>(event)->reason() != Qt::PopupFocusReason)
            || (type == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape)) {
            cancel();
        }
    } else if (type == QEvent::Hide && lookup_) {
        // QCompleter 在 activated 之前隱藏清單，下一輪才釋放資料。
        // QCompleter hides the popup before activated. Release dismissed rows on the next turn.
        QMetaObject::invokeMethod(lookup_.get(), [this] {
            if (!chooser_->popup()->isVisible()) {
                cancel();
            }
        }, Qt::QueuedConnection);
    }
    return false;
}

bool EditorLsp::Completion::current() const {
    if (!lookup_ || lookup_->work->cancelled.load() || lookup_->client != link_->client_ || !link_->ready()
        || editor_->isReadOnly() || editor_->textRevision() != lookup_->revision || !editor_->isVisible()) {
        return false;
    }
    const auto cursor = editor_->textCursor();
    return !cursor.hasSelection() && cursor.position() == lookup_->position;
}

void EditorLsp::Completion::cancel() {
    automatic_.stop();
    lookup_.reset();
    if (!results_.rows.isEmpty()) {
        chooser_->popup()->hide();
        beginResetModel();
        results_ = {};
        endResetModel();
    }
}

void EditorLsp::Completion::typed(const QString& text) {
    if (link_->client_ && link_->client_->completionTriggers().contains(text)) {
        request(false, text);
    } else if (text == QStringLiteral("\b") || (text.size() == 1 && identifierChar(text.front()))) {
        automatic_.start();
    } else {
        automatic_.stop();
    }
}

void EditorLsp::Completion::request(bool explicitRequest, const QString& trigger) {
    cancel();
    if (!link_->supports(QStringLiteral("completionProvider"))) {
        if (explicitRequest) {
            emit link_->message(EditorLsp::tr("No language server for completion"));
        }
        return;
    }
    const auto cursor = editor_->textCursor();
    if (cursor.hasSelection() || editor_->isReadOnly() || !editor_->hasFocus()) {
        return;
    }
    const int position = cursor.position();
    const int start = prefixStart(editor_->currentText(), position);
    if (start < 0 || (!explicitRequest && trigger.isEmpty() && start == position)) {
        return;
    }
    QJsonObject context{{"triggerKind", trigger.isEmpty() ? 1 : 2}};
    if (!trigger.isEmpty()) {
        context.insert("triggerCharacter", trigger);
    }
    QJsonObject params = link_->positionParams(position);
    params.insert("context", context);
    const QPointer<LspClient> client = link_->client_;
    lookup_ = std::make_unique<Lookup>(client, editor_, start, position);
    connect(client, &LspClient::stopped, lookup_.get(), [this] { cancel(); });
    connect(client, &QObject::destroyed, lookup_.get(), [this] { cancel(); });
    const QPointer<Lookup> query = lookup_.get();
    const int id = client->request("textDocument/completion", params, query,
                                   [this](const QJsonValue& result, const QJsonObject& error) {
        lookup_->request = -1;
        if (error.isEmpty() && current()) {
            rankReply(result);
        } else {
            cancel();
        }
    });
    if (query) {
        query->request = id;
    } else if (client) {
        client->cancelRequest(id);
    }
}

void EditorLsp::Completion::rankReply(const QJsonValue& result) {
    lookup_->work->reply = result;
    const std::weak_ptr<RankingWork> pending = lookup_->work;
    auto* watcher = new QFutureWatcher<RankedCompletions>(this);
    connect(lookup_.get(), &QObject::destroyed, watcher, &QObject::deleteLater);
    connect(watcher, &QFutureWatcherBase::finished, watcher, &QObject::deleteLater);
    connect(watcher, &QFutureWatcherBase::finished, lookup_.get(), [this, watcher] {
        if (current() && editor_->hasFocus()) {
            show(watcher->future().takeResult());
        } else {
            cancel();
        }
    });
    QTimer::singleShot(kReportDelayMs, watcher, [this, watcher, pending] {
        if (!watcher->isFinished() && lookup_ && lookup_->work == pending.lock()) {
            BackgroundTasks::instance().start(watcher, EditorLsp::tr("Ranking completions…"), [this, pending] {
                if (lookup_ && lookup_->work == pending.lock()) {
                    cancel();
                }
            });
        }
    });
    watcher->setFuture(QtConcurrent::run(rank, pending, lookup_->prefix));
}

void EditorLsp::Completion::show(RankedCompletions results) {
    if (results.rows.isEmpty()) {
        cancel();
        return;
    }
    beginResetModel();
    results_ = std::move(results);
    endResetModel();
    chooser_->popup()->setCurrentIndex(chooser_->completionModel()->index(0, 0));
    QRect rect = editor_->cursorRect();
    rect.translate(editor_->viewport()->x(), 0);
    rect.setWidth(scaled(kPopupWidth));
    chooser_->complete(rect);
}

void EditorLsp::Completion::insert(const QModelIndex& index) {
    if (!current() || !index.isValid()) {
        return;
    }
    const int row = index.data(kEntryIndexRole).toInt();
    if (row < 0 || row >= rowCount()) {
        return;
    }
    // insertText 會同步清空模型，所以這裡保留值的副本。
    // insertText synchronously clears the model, so keep a value copy.
    const auto entry = results_.rows.at(row);
    int start = lookup_->start;
    int end = lookup_->position;
    if (entry.hasEdit) {
        const auto& range = entry.edit.range;
        start = editor_->positionAt(range.start);
        end = editor_->positionAt(range.end);
        if (start > lookup_->position || end < lookup_->position || editor_->lspPosition(start) != range.start
            || editor_->lspPosition(end) != range.end) {
            cancel();
            return;
        }
    }
    QTextCursor cursor = editor_->textCursor();
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.beginEditBlock();
    cursor.insertText(entry.hasEdit ? entry.edit.newText : entry.insertText);
    cursor.endEditBlock();
    editor_->setTextCursor(cursor);
    cancel();
}

void EditorLsp::setupCompletion() {
    completion_ = new Completion(this);
}

void EditorLsp::requestCompletion(bool explicitRequest, const QString& triggerCharacter) {
    completion_->request(explicitRequest, triggerCharacter);
}

QString EditorLsp::completionWeights() const {
    return completion_->weights();
}

}  // namespace je
