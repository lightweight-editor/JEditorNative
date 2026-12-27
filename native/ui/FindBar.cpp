#include "ui/FindBar.h"

#include "core/ReplaceInFiles.h"
#include "core/TextSearch.h"
#include "ui/CodeEditor.h"
#include "ui/Icons.h"
#include "ui/TabPageRow.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QFutureWatcher>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QShortcut>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QtConcurrentRun>

#include <algorithm>
#include <limits>

namespace je {

namespace {

constexpr int kHistoryLimit = 20;
// 以 16 像素行高設計的尺寸，經 scaled() 跟著字型縮放 / Sizes designed at a 16-pixel line height, scaled with the font.
constexpr int kButtonDesignSize = 26;
constexpr int kIconDesignSize = 16;
constexpr int kFieldDesignWidth = 420;
constexpr int kMarginDesignX = 6;
constexpr int kMarginDesignY = 4;
constexpr int kSpacingDesign = 4;

bool inScope(const QRegularExpressionMatch& match, int start, int end) {
    return match.capturedLength() > 0 && (start < 0 || (match.capturedStart() >= start && match.capturedEnd() <= end));
}

// 尋找與取代的歷程，所有視窗共用 / The find and replace histories, shared by every window.
QStringList& historyFor(bool replace) {
    static QStringList findHistory;
    static QStringList replaceHistory;
    return replace ? replaceHistory : findHistory;
}

QToolButton* makeButton(IconId id, const QString& name, const QString& keys, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setAutoRaise(true);
    button->setIcon(icon(id));
    button->setIconSize(QSize(scaled(kIconDesignSize), scaled(kIconDesignSize)));
    button->setFixedSize(scaled(kButtonDesignSize), scaled(kButtonDesignSize));
    button->setToolTip(keys.isEmpty() ? name : name + QStringLiteral("  ") + keys);
    button->setAccessibleName(name);
    button->setFocusPolicy(Qt::TabFocus);
    return button;
}

QToolButton* makeToggle(IconId id, const QString& name, const QString& keys, QWidget* parent) {
    QToolButton* button = makeButton(id, name, keys, parent);
    button->setCheckable(true);
    return button;
}

QToolButton* makeTextButton(const QString& text, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setFocusPolicy(Qt::TabFocus);
    return button;
}

}  // namespace

FindBar::FindBar(QWidget* parent)
    : QWidget(parent),
      find_(new QLineEdit(this)),
      replace_(new QLineEdit(this)),
      caseSensitive_(makeToggle(IconId::MatchCase, tr("Match case"), {}, this)),
      wholeWord_(makeToggle(IconId::WholeWord, tr("Words"), {}, this)),
      regex_(makeToggle(IconId::Regex, tr("Regex"), {}, this)),
      inSelection_(makeToggle(IconId::InSelection, tr("In selection"), QStringLiteral("Ctrl+Alt+E"), this)),
      expand_(makeButton(IconId::ChevronRight, tr("Replace"), QStringLiteral("Ctrl+R"), this)),
      place_(new TabPageRow(this)),
      count_(new QLabel(this)),
      replaceButton_(makeTextButton(tr("Replace"), this)),
      replaceAllButton_(makeTextButton(tr("Replace all"), this)),
      searchTimer_(new QTimer(this)) {
    find_->setObjectName(QStringLiteral("findText"));
    count_->setObjectName(QStringLiteral("findCount"));
    searchTimer_->setSingleShot(true);
    searchTimer_->setInterval(kSearchDelayMs);
    connect(searchTimer_, &QTimer::timeout, this, &FindBar::searchInBackground);
    find_->setPlaceholderText(tr("Find"));
    replace_->setPlaceholderText(tr("Replace"));
    find_->setClearButtonEnabled(true);
    replace_->setClearButtonEnabled(true);
    find_->setToolTip(tr("Alt+Down shows recent searches"));
    find_->installEventFilter(this);
    replace_->installEventFilter(this);
    createLayout();
    connectControls();
    hide();
}

void FindBar::connectControls() {
    connect(find_, &QLineEdit::textChanged, this, &FindBar::refreshMatches);
    connect(find_, &QLineEdit::returnPressed, this, [this] { findNext(false); });
    connect(replace_, &QLineEdit::returnPressed, this, [this] { replace(false); });
    for (QToolButton* option : {caseSensitive_, wholeWord_, regex_}) {
        connect(option, &QToolButton::toggled, this, &FindBar::refreshMatches);
    }
    connect(expand_, &QToolButton::clicked, this, [this] { setReplaceVisible(replace_->isHidden()); });
    connect(replaceButton_, &QToolButton::clicked, this, [this] { replace(false); });
    connect(replaceAllButton_, &QToolButton::clicked, this, [this] { replace(true); });
    connect(inSelection_, &QToolButton::toggled, this, &FindBar::setInSelection);
    auto* selectionShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_E), this);
    selectionShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(selectionShortcut, &QShortcut::activated, inSelection_, &QToolButton::toggle);
}

FindBar::~FindBar() {
    cancelSearch();
}

void FindBar::createLayout() {
    auto* previous = makeButton(IconId::ArrowUp, tr("Find Previous"), QStringLiteral("Shift+Enter"), this);
    auto* next = makeButton(IconId::ArrowDown, tr("Find Next"), QStringLiteral("Enter"), this);
    auto* close = makeButton(IconId::Close, tr("Close"), QStringLiteral("Esc"), this);
    auto* grid = new QGridLayout(this);
    grid->setContentsMargins(scaled(kMarginDesignX), scaled(kMarginDesignY), scaled(kMarginDesignX), scaled(kMarginDesignY));
    grid->setSpacing(scaled(kSpacingDesign));
    // 欄位再寬也讀不到更多，留在左邊讓選項與計數靠近它 / A wider field shows nothing more, so it stays on the left with the
    // options and the count close to it.
    find_->setMaximumWidth(scaled(kFieldDesignWidth));
    replace_->setMaximumWidth(scaled(kFieldDesignWidth));
    auto* tools = new QHBoxLayout;
    tools->setSpacing(0);
    for (QWidget* widget : QList<QWidget*>{caseSensitive_, wholeWord_, regex_, inSelection_, previous, next}) {
        tools->addWidget(widget);
    }
    tools->addSpacing(uiUnit() / 2);
    tools->addWidget(count_);
    tools->addStretch();
    tools->addWidget(close);
    auto* replacing = new QHBoxLayout;
    replacing->setSpacing(scaled(kSpacingDesign));
    replacing->addWidget(replaceButton_);
    replacing->addWidget(replaceAllButton_);
    replacing->addStretch();
    grid->addWidget(expand_, 0, 0);
    grid->addWidget(find_, 0, 1);
    grid->addLayout(tools, 0, 2);
    grid->addWidget(replace_, 1, 1);
    grid->addLayout(replacing, 1, 2);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);
    connect(previous, &QToolButton::clicked, this, [this] { findNext(true); });
    connect(next, &QToolButton::clicked, this, [this] { findNext(false); });
    connect(close, &QToolButton::clicked, this, &FindBar::closeBar);
}

void FindBar::setReplaceVisible(bool visible) {
    for (QWidget* widget : QList<QWidget*>{replace_, replaceButton_, replaceAllButton_}) {
        widget->setVisible(visible);
    }
    expand_->setIcon(icon(visible ? IconId::ChevronDown : IconId::ChevronRight));
}

std::optional<QRegularExpression> FindBar::pattern() const {
    SearchOptions options;
    options.text = find_->text();
    options.caseSensitive = caseSensitive_->isChecked();
    options.wholeWord = wholeWord_->isChecked();
    options.regex = regex_->isChecked();
    return buildSearchPattern(options, nullptr);
}

void FindBar::paintEvent(QPaintEvent*) {
    // 和分頁列同色，底下一條細線和編輯區分開 / The tab row's colour, with a thin line separating it from the editor.
    QPainter painter(this);
    const Theme& theme = currentTheme();
    painter.fillRect(rect(), theme.panelBackground);
    painter.fillRect(0, height() - 1, width(), 1, theme.border);
}

void FindBar::setEditor(CodeEditor* editor) {
    cancelSearch();
    if (editor_ != nullptr) {
        editor_->setSearchMatches({});
        editor_->disconnect(this);
    }
    editor_ = editor;
    if (editor_ == nullptr) {
        hide();
        return;
    }
    for (QWidget* widget = editor_->parentWidget(); widget != nullptr; widget = widget->parentWidget()) {
        if (auto* tabs = qobject_cast<QTabWidget*>(widget)) {
            place_->moveTo(tabs);
            break;
        }
    }
    if (isVisible()) {
        connect(editor_, &QPlainTextEdit::textChanged, this, &FindBar::refreshMatches);
        connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, &FindBar::updateCount);
        refreshMatches();
    }
}

void FindBar::showBar(bool withReplace) {
    setReplaceVisible(withReplace);
    if (editor_ != nullptr) {
        const QString selected = editor_->textCursor().selectedText();
        if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) {
            find_->setText(selected);
        }
        // 選了多行時像 PyCharm 一樣自動只在選取範圍內找 / A multi-line selection searches only inside it, as in PyCharm.
        const QSignalBlocker blocker(inSelection_);
        inSelection_->setChecked(selected.contains(QChar::ParagraphSeparator));
        setInSelection(inSelection_->isChecked());
        editor_->disconnect(this);
        connect(editor_, &QPlainTextEdit::textChanged, this, &FindBar::refreshMatches);
        connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, &FindBar::updateCount);
    }
    show();
    find_->setFocus();
    find_->selectAll();
    refreshMatches();
}

FindBar::Matches FindBar::collectMatches(const QString& text, const QRegularExpression& pattern, int scopeStart,
                                         int scopeEnd, const std::atomic_bool* cancel) {
    Matches result;
    QRegularExpressionMatchIterator it = pattern.globalMatch(text);
    while (it.hasNext()) {
        // 每個符合處都看一次是否已被取代；寬鬆的原子讀取幾乎不花成本
        // Check for supersession at every match; a relaxed atomic load costs next to nothing.
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            return {};
        }
        const QRegularExpressionMatch match = it.next();
        if (!inScope(match, scopeStart, scopeEnd)) {
            continue;
        }
        ++result.total;
        if (result.spans.size() < kMaxHighlights) {
            result.spans.append({static_cast<int>(match.capturedStart()), static_cast<int>(match.capturedEnd())});
        } else if (result.total % kMaxHighlights == 0) {
            result.resumeOffsets.append(static_cast<int>(match.capturedEnd()));
        }
    }
    return result;
}

void FindBar::refreshMatches() {
    cancelSearch();
    if (editor_ == nullptr || !isVisible()) {
        return;
    }
    syncScope();
    const std::optional<QRegularExpression> expression = pattern();
    if (!expression) {
        editor_->setSearchMatches({});
        matches_ = {};
        count_->setText(find_->text().isEmpty() ? QString() : tr("invalid"));
        return;
    }
    // 小文件立刻找，回饋即時；大文件等打字停下來再交給工作執行緒，按鍵不會卡住
    // A small document is searched at once for instant feedback; a large one waits for typing to pause and
    // goes to a worker, so keystrokes never stall.
    if (editor_->currentText().size() <= kSyncSearchChars) {
        showMatches(collectMatches(editor_->currentText(), *expression, scopeStart_, scopeEnd_));
        return;
    }
    count_->setText(QStringLiteral("…"));
    searchTimer_->start();
}

void FindBar::searchInBackground() {
    cancelSearch();
    if (editor_ == nullptr || !isVisible()) {
        return;
    }
    syncScope();
    const std::optional<QRegularExpression> expression = pattern();
    if (!expression) {
        return;
    }
    const auto token = std::make_shared<std::atomic_bool>(false);
    search_ = token;
    const int revision = editor_->textRevision();
    auto* watcher = new QFutureWatcher<Matches>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token, revision] {
        watcher->deleteLater();
        // 被取代或文字已變的結果直接丟掉 / A superseded result, or one for older text, is dropped.
        if (search_ != token || token->load() || editor_ == nullptr || editor_->textRevision() != revision) {
            return;
        }
        search_.reset();
        showMatches(watcher->future().takeResult());
    });
    // 工作執行緒用自己的 QRegularExpression，不和 UI 執行緒共用 / The worker builds its own QRegularExpression.
    watcher->setFuture(QtConcurrent::run([text = editor_->currentText(), source = expression->pattern(),
                                          options = expression->patternOptions(), from = scopeStart_, to = scopeEnd_, token] {
        return collectMatches(text, QRegularExpression(source, options), from, to, token.get());
    }));
}

void FindBar::showMatches(const Matches& matches) {
    QList<QTextCursor> cursors;
    cursors.reserve(matches.spans.size());
    for (const auto& [start, end] : matches.spans) {
        QTextCursor cursor(editor_->document());
        cursor.setPosition(start);
        cursor.setPosition(end, QTextCursor::KeepAnchor);
        cursors.append(cursor);
    }
    editor_->setSearchMatches(cursors);
    matches_ = matches;
    updateCount();
}

int FindBar::currentMatch() const {
    const QTextCursor cursor = editor_->textCursor();
    const std::pair selected{cursor.selectionStart(), cursor.selectionEnd()};
    const auto found = std::lower_bound(matches_.spans.cbegin(), matches_.spans.cend(), selected);
    return found != matches_.spans.cend() && *found == selected ? static_cast<int>(found - matches_.spans.cbegin()) + 1 : 0;
}

void FindBar::updateCount() {
    // 正在背景找時保留「…」，舊的數字已經不對 / While a background search runs the "…" stays, since the old numbers are wrong.
    if (editor_ == nullptr || search_ != nullptr || searchTimer_->isActive() || find_->text().isEmpty() || !pattern()) {
        return;
    }
    const int current = currentMatch();
    count_->setText(current > 0 ? QStringLiteral("%1 / %2").arg(current).arg(matches_.total) : tr("%n match(es)", nullptr, matches_.total));
}

void FindBar::cancelSearch() {
    searchTimer_->stop();
    if (search_) {
        search_->store(true);
        search_.reset();
    }
}

int FindBar::searchOffset(int position) const {
    if (!isVisible() || search_ || searchTimer_->isActive()) {
        return 0;
    }
    const auto& offsets = matches_.resumeOffsets;
    const auto next = std::upper_bound(offsets.cbegin(), offsets.cend(), position);
    if (next != offsets.cbegin()) {
        return *std::prev(next);
    }
    const auto& spans = matches_.spans;
    const auto it = std::upper_bound(spans.cbegin(), spans.cend(), position,
                                     [](int pos, const auto& span) { return pos < span.second; });
    return it == spans.cbegin() ? 0 : std::prev(it)->second;
}

void FindBar::findNext(bool backward) {
    const auto expression = pattern();
    if (!editor_ || !expression) {
        return;
    }
    syncScope();
    const auto cursor = editor_->textCursor();
    const int offset = backward ? 0 : searchOffset(cursor.selectionEnd());
    std::pair<int, int> found{-1, -1};
    auto wrap = offset > 0 ? matches_.spans.first() : found;
    for (auto it = expression->globalMatch(editor_->currentText(), offset); it.hasNext();) {
        const auto match = it.next();
        if (!inScope(match, scopeStart_, scopeEnd_)) {
            continue;
        }
        const std::pair span{static_cast<int>(match.capturedStart()), static_cast<int>(match.capturedEnd())};
        if (backward || wrap.first < 0) {
            wrap = span;
        }
        if (backward ? span.first < cursor.selectionStart() : span.first >= cursor.selectionEnd()) {
            found = span;
            if (!backward) {
                break;
            }
        }
    }
    if (found.first < 0) {
        found = wrap;
    }
    if (found.first < 0) {
        return;
    }
    remember(find_);
    QTextCursor target(editor_->document());
    target.setPosition(found.first);
    target.setPosition(found.second, QTextCursor::KeepAnchor);
    editor_->setTextCursor(target);
    editor_->centerCursor();
}

void FindBar::replace(bool all) {
    const auto expression = pattern();
    if (!editor_ || editor_->isReadOnly() || !expression) {
        return;
    }
    syncScope();
    const auto cursor = editor_->textCursor();
    if (!all && !cursor.hasSelection()) {
        findNext(false);
        return;
    }
    const QString& source = editor_->currentText();
    const int from = all ? std::max(0, scopeStart_) : cursor.selectionStart();
    const int scopeEnd = scopeEnd_ < 0 ? static_cast<int>(source.size()) : scopeEnd_;
    const int to = all ? scopeEnd : cursor.selectionEnd();
    const QString replacement = replace_->text();
    const bool regex = regex_->isChecked();
    const qsizetype limit = std::numeric_limits<int>::max() - 1 - (source.size() - (to - from));
    QString result;
    qsizetype last = from;
    for (auto it = expression->globalMatch(source, searchOffset(from)); it.hasNext();) {
        const auto match = it.next();
        if (match.capturedStart() >= to) {
            break;
        }
        if (!inScope(match, scopeStart_, scopeEnd_)
            || (!all && (match.capturedStart() != from || match.capturedEnd() != to))) {
            continue;
        }
        result += QStringView(source).sliced(last, match.capturedStart() - last);
        if (!appendReplacement(result, replacement, match, regex, limit)) {
            return;
        }
        last = match.capturedEnd();
    }
    if (last > from) {
        result += QStringView(source).sliced(last, to - last);
        if (result.size() <= limit && result != QStringView(source).sliced(from, to - from)) {
            replaceRange(from, to, result);
        }
    }
    if (all) {
        remember(find_);
        remember(replace_);
    } else {
        findNext(false);
    }
}

void FindBar::replaceRange(int from, int to, const QString& text) {
    if (scopeStart_ < 0 && from == 0 && to == editor_->currentText().size()) {
        editor_->replaceAllText(text);
        return;
    }
    const int start = scopeStart_;
    const int end = scopeEnd_;
    QTextCursor edit(editor_->document());
    edit.setPosition(from);
    edit.setPosition(to, QTextCursor::KeepAnchor);
    edit.insertText(text);
    if (start >= 0) {
        scope_.setPosition(start);
        scope_.setPosition(end + (edit.position() - to), QTextCursor::KeepAnchor);
        refreshMatches();
    }
}

void FindBar::setInSelection(bool on) {
    scope_ = on && editor_ != nullptr && editor_->textCursor().hasSelection() ? editor_->textCursor() : QTextCursor();
    refreshMatches();
}

void FindBar::syncScope() {
    const bool valid = !scope_.isNull() && editor_ != nullptr && scope_.document() == editor_->document();
    const int empty = inSelection_->isChecked() ? 0 : -1;
    scopeStart_ = valid ? scope_.selectionStart() : empty;
    scopeEnd_ = valid ? scope_.selectionEnd() : empty;
}

void FindBar::remember(QLineEdit* field) {
    const QString text = field->text();
    if (text.isEmpty()) {
        return;
    }
    QStringList& history = historyFor(field == replace_);
    history.removeAll(text);
    history.prepend(text);
    while (history.size() > kHistoryLimit) {
        history.removeLast();
    }
}

void FindBar::showHistory(QLineEdit* field) {
    const QStringList& history = historyFor(field == replace_);
    if (history.isEmpty()) {
        return;
    }
    QMenu menu(this);
    for (const QString& entry : history) {
        menu.addAction(entry, this, [field, entry] { field->setText(entry); });
    }
    menu.exec(field->mapToGlobal(field->rect().bottomLeft()));
}

bool FindBar::eventFilter(QObject* watched, QEvent* event) {
    if ((watched == find_ || watched == replace_) && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (watched == find_ && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
            && key->modifiers() == Qt::ShiftModifier) {
            findNext(true);
            return true;
        }
        if (key->key() == Qt::Key_Down && key->modifiers() == Qt::AltModifier) {
            showHistory(static_cast<QLineEdit*>(watched));
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FindBar::closeBar() {
    cancelSearch();
    if (editor_ != nullptr) {
        editor_->setSearchMatches({});
        editor_->disconnect(this);
        editor_->setFocus();
    }
    hide();
}

void FindBar::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        closeBar();
        return;
    }
    if (event->key() == Qt::Key_F3) {
        findNext((event->modifiers() & Qt::ShiftModifier) != 0);
        return;
    }
    QWidget::keyPressEvent(event);
}

}  // namespace je
