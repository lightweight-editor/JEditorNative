#include "ui/EditorLsp.h"

#include "core/BackgroundTasks.h"
#include "core/ExtraLanguageServers.h"
#include "core/LspClient.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/LspManager.h"
#include "ui/PytestFixtureAssist.h"
#include "ui/UiMetrics.h"

#include <QAbstractItemView>
#include <QAbstractListModel>
#include <QCompleter>
#include <QFocusEvent>
#include <QFutureWatcher>
#include <QKeyEvent>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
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
// 請求已回覆（或伺服器已停）的標記，和尚未送出的 -1 區分 / Marks a request as answered (or its server as stopped),
// apart from -1 for one not yet sent.
constexpr int kAnswered = -2;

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
    /// 每個伺服器一份回覆，主要伺服器在前 / One reply per server, the primary's first.
    QList<QJsonValue> replies;
    std::atomic_bool cancelled{false};
};

RankedCompletions rank(std::weak_ptr<RankingWork> pending, const QString& prefix) {
    const auto work = pending.lock();
    if (!work) {
        return {};
    }
    // 只有背景工作會讀取回覆。排隊時被取消的工作只留下 weak_ptr，不保留整包 JSON。
    // Only the worker consumes the reply. Cancelled queued work retains a weak_ptr, not the JSON payload.
    const QList<QJsonValue> replies = std::move(work->replies);
    QList<QList<CompletionEntry>> perServer;
    for (const QJsonValue& reply : replies) {
        perServer.append(parseCompletions(reply, prefix, &work->cancelled));
        if (work->cancelled.load(std::memory_order_relaxed)) {
            return {};
        }
    }
    // 各伺服器的結果合併：主要伺服器在前，label 與 kind 相同的只留一個
    // Merge every server's answer: the primary's first, one entry per label and kind.
    RankedCompletions results;
    results.rows = mergeCompletions(perServer);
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

// 每次查詢獨享連線的生命週期，也是所有請求的情境物件。重打、移動或關閉編輯器都會同時取消每個伺服器的請求與本機工作。
// A query owns its connections and is the context of every request. Typing, moving or closing cancels each server's
// request and the local work together.
struct Lookup final : QObject {
    Lookup(LspClient* server, CodeEditor* editor, int from, int caret)
        : client(server), primary(server != nullptr), revision(editor->textRevision()), start(from), position(caret),
          prefix(editor->currentText().mid(from, caret - from)) {}

    ~Lookup() override {
        work->cancelled.store(true);
        for (const auto& [server, id] : std::as_const(requests)) {
            if (server && id >= 0) {
                server->cancelRequest(id);
            }
        }
    }

    /// 送出時的主要伺服器；只有附加伺服器回答時為空 / The primary server when sent; null when only additional servers answer.
    QPointer<LspClient> client;
    bool primary;
    int revision;
    int start;
    int position;
    QString prefix;
    /// 每個伺服器的請求編號 / Each server's request id.
    QList<std::pair<QPointer<LspClient>, int>> requests;
    QList<QJsonValue> replies;
    qsizetype pending = 0;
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
    void ask(qsizetype index, LspClient* client, const QJsonObject& params, bool primary);
    void askFixtures(const PytestSlot& slot);
    QJsonObject completionParams(int position, const QString& trigger, bool primary) const;
    void answer(qsizetype index, const QJsonValue& result);
    void rankReply();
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
    if (!lookup_ || lookup_->work->cancelled.load()
        || (lookup_->primary && (lookup_->client != link_->client_ || !link_->ready())) || editor_->isReadOnly() || editor_->textRevision() != lookup_->revision || !editor_->isVisible()) {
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
    const auto triggers = [&text](const LspClient* client) { return client != nullptr && client->completionTriggers().contains(text); };
    const QList<QPointer<LspClient>> extras = link_->extraClients(QStringLiteral("completionProvider"));
    if (triggers(link_->client_) || std::any_of(extras.cbegin(), extras.cend(), triggers)) {
        request(false, text);
    } else if (text == QStringLiteral("\b") || (text.size() == 1 && identifierChar(text.front()))) {
        automatic_.start();
    } else {
        automatic_.stop();
    }
}

void EditorLsp::Completion::request(bool explicitRequest, const QString& trigger) {
    cancel();
    bool primary = link_->supports(QStringLiteral("completionProvider"));
    QList<QPointer<LspClient>> servers = link_->extraClients(QStringLiteral("completionProvider"));
    const auto cursor = editor_->textCursor();
    const int position = cursor.position();
    // pytest：測試或 fixture 的參數列裡另外補 fixture 名稱，放在最前面
    // pytest: inside a test or fixture's parameter list, fixture names come as an extra answer, ranked first.
    std::optional<PytestSlot> fixtures;
    if (trigger.isEmpty()) {
        fixtures = pytestCompletionSlot(editor_, position);
    }
    if (!primary && servers.isEmpty() && !fixtures) {
        if (explicitRequest) {
            emit link_->message(EditorLsp::tr("No language server for completion"));
        }
        return;
    }
    if (cursor.hasSelection() || editor_->isReadOnly() || !editor_->hasFocus()) {
        return;
    }
    const int start = prefixStart(editor_->currentText(), position);
    if (start < 0 || (!explicitRequest && trigger.isEmpty() && start == position)) {
        return;
    }
    // 觸發字元只送給登記了它的伺服器（例如 Tailwind 的引號與空白）/ A trigger character goes only to the servers that
    // registered it (Tailwind's quotes and space, say).
    if (!trigger.isEmpty()) {
        primary = primary && link_->client_->completionTriggers().contains(trigger);
        servers.removeIf([&trigger](const QPointer<LspClient>& server) { return !server->completionTriggers().contains(trigger); });
    }
    const QJsonObject params = completionParams(position, trigger, primary);
    if (primary) {
        servers.prepend(link_->client_);
    }
    const qsizetype extra = fixtures ? 1 : 0;
    if (servers.isEmpty() && extra == 0) {
        return;
    }
    lookup_ = std::make_unique<Lookup>(primary ? link_->client_.data() : nullptr, editor_, start, position);
    lookup_->replies.resize(servers.size() + extra);
    lookup_->pending = servers.size() + extra;
    if (fixtures) {
        askFixtures(*fixtures);
    }
    for (qsizetype i = 0; i < servers.size() && lookup_; ++i) {
        ask(i + extra, servers.at(i), params, primary && i == 0);
    }
}

QJsonObject EditorLsp::Completion::completionParams(int position, const QString& trigger, bool primary) const {
    QJsonObject context{{"triggerKind", trigger.isEmpty() ? 1 : 2}};
    if (!trigger.isEmpty()) {
        context.insert("triggerCharacter", trigger);
    }
    QJsonObject params = primary ? link_->positionParams(position)
                                 : QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(editor_->filePath())}}},
                                               {"position", toJson(editor_->lspPosition(position))}};
    params.insert("context", context);
    return params;
}

// fixture 的答案佔第一格，沒有伺服器請求編號；查詢取消時 Lookup 消失，工作結果就不會送回
// The fixtures' answer takes the first slot, with no server request id; a cancelled lookup takes the worker's result
// with it.
void EditorLsp::Completion::askFixtures(const PytestSlot& slot) {
    Lookup* query = lookup_.get();
    query->requests.append({nullptr, -1});
    const qsizetype index = query->requests.size() - 1;
    requestPytestCompletions(editor_, link_->manager_->projectRoot(), slot, query,
                             [this, index](const QJsonArray& items) { answer(index, items); });
}

void EditorLsp::Completion::ask(qsizetype index, LspClient* client, const QJsonObject& params, bool primary) {
    Lookup* query = lookup_.get();
    // 主要伺服器停了就整個取消；附加伺服器停了只當它沒有結果
    // When the primary stops the lookup is cancelled; an additional server that stops just counts as having no answer.
    if (primary) {
        connect(client, &LspClient::stopped, query, [this] { cancel(); });
        connect(client, &QObject::destroyed, query, [this] { cancel(); });
    } else {
        connect(client, &LspClient::stopped, query, [this, index] { answer(index, QJsonValue()); });
        connect(client, &QObject::destroyed, query, [this, index] { answer(index, QJsonValue()); });
    }
    query->requests.append({client, -1});
    const QPointer<Lookup> guard = query;
    const int id = client->request("textDocument/completion", params, query,
                                   [this, index](const QJsonValue& result, const QJsonObject& error) {
        answer(index, error.isEmpty() ? result : QJsonValue());
    });
    if (guard && guard->requests.at(index).second != kAnswered) {
        guard->requests[index].second = id;
    } else if (!guard && client != nullptr) {
        client->cancelRequest(id);
    }
}

void EditorLsp::Completion::answer(qsizetype index, const QJsonValue& result) {
    if (!lookup_ || index >= lookup_->requests.size() || lookup_->requests.at(index).second == kAnswered) {
        return;
    }
    lookup_->requests[index].second = kAnswered;
    lookup_->replies[index] = result;
    if (--lookup_->pending > 0) {
        return;
    }
    if (current()) {
        rankReply();
    } else {
        cancel();
    }
}

void EditorLsp::Completion::rankReply() {
    lookup_->work->replies = std::move(lookup_->replies);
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
