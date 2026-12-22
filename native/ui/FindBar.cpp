#include "ui/FindBar.h"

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
    connect(replace_, &QLineEdit::returnPressed, this, &FindBar::replaceOne);
    for (QToolButton* option : {caseSensitive_, wholeWord_, regex_}) {
        connect(option, &QToolButton::toggled, this, &FindBar::refreshMatches);
    }
    connect(expand_, &QToolButton::clicked, this, [this] { setReplaceVisible(replace_->isHidden()); });
    connect(replaceButton_, &QToolButton::clicked, this, &FindBar::replaceOne);
    connect(replaceAllButton_, &QToolButton::clicked, this, &FindBar::replaceAll);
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
        const bool inside = scopeStart < 0 || (match.capturedStart() >= scopeStart && match.capturedEnd() <= scopeEnd);
        if (match.capturedLength() == 0 || !inside) {
            continue;
        }
        ++result.total;
        if (result.spans.size() < kMaxHighlights) {
            result.spans.append({static_cast<int>(match.capturedStart()), static_cast<int>(match.capturedEnd())});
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

void FindBar::findNext(bool backward) {
    if (editor_ == nullptr) {
        return;
    }
    const std::optional<QRegularExpression> expression = pattern();
    if (!expression) {
        return;
    }
    syncScope();
    const QString& text = editor_->currentText();
    const QTextCursor cursor = editor_->textCursor();
    QRegularExpressionMatch found;
    if (backward) {
        // 往回找：取游標之前最後一個符合處，沒有就從結尾繞回來
        // Backwards: the last match before the cursor, wrapping around from the end.
        QRegularExpressionMatchIterator it = expression->globalMatch(text);
        QRegularExpressionMatch last;
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            if (match.capturedLength() == 0 || !inScope(match.capturedStart(), match.capturedEnd())) {
                continue;
            }
            if (match.capturedStart() < cursor.selectionStart()) {
                found = match;
            }
            last = match;
        }
        if (!found.hasMatch()) {
            found = last;
        }
    } else {
        found = expression->match(text, std::max(cursor.selectionEnd(), scopeStart_));
        if (!found.hasMatch() || found.capturedLength() == 0 || !inScope(found.capturedStart(), found.capturedEnd())) {
            found = expression->match(text, std::max(0, scopeStart_));
        }
        if (found.hasMatch() && !inScope(found.capturedStart(), found.capturedEnd())) {
            return;
        }
    }
    if (!found.hasMatch() || found.capturedLength() == 0) {
        return;
    }
    remember(find_);
    QTextCursor target(editor_->document());
    target.setPosition(static_cast<int>(found.capturedStart()));
    target.setPosition(static_cast<int>(found.capturedEnd()), QTextCursor::KeepAnchor);
    editor_->setTextCursor(target);
    editor_->centerCursor();
}

void FindBar::replaceOne() {
    // 取代經由 QTextCursor，不受唯讀旗標保護，所以唯讀的編輯器（差異、預覽）要在這裡擋下
    // Replacing goes through QTextCursor, which ignores the read-only flag, so read-only editors
    // (diffs, previews) are refused here.
    if (editor_ == nullptr || editor_->isReadOnly()) {
        return;
    }
    const std::optional<QRegularExpression> expression = pattern();
    if (!expression) {
        return;
    }
    QTextCursor cursor = editor_->textCursor();
    const QString selected = cursor.selectedText();
    const QRegularExpressionMatch match = expression->match(selected);
    if (cursor.hasSelection() && match.hasMatch() && match.capturedLength() == selected.size()) {
        QString replacement = selected;
        replacement.replace(*expression, replace_->text());
        cursor.insertText(regex_->isChecked() ? replacement : replace_->text());
    }
    findNext(false);
}

void FindBar::replaceAll() {
    if (editor_ == nullptr || editor_->isReadOnly()) {
        return;
    }
    const std::optional<QRegularExpression> expression = pattern();
    if (!expression) {
        return;
    }
    remember(find_);
    remember(replace_);
    syncScope();
    // 只在選取範圍內時只換那一段，仍是一個復原步驟 / In selection only, just that span changes, still one undo step.
    const bool scoped = scopeStart_ >= 0;
    const int from = scoped ? scopeStart_ : 0;
    const int to = scoped ? scopeEnd_ : static_cast<int>(editor_->currentText().size());
    QString text = editor_->currentText().mid(from, to - from);
    if (regex_->isChecked()) {
        text.replace(*expression, replace_->text());
    } else {
        // 不是正規表示式時，取代文字裡的 \1 之類要照字面放進去
        // Without regex, a \1 in the replacement must go in literally.
        QString result;
        qsizetype last = 0;
        QRegularExpressionMatchIterator it = expression->globalMatch(text);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            result += QStringView(text).mid(last, match.capturedStart() - last);
            result += replace_->text();
            last = match.capturedEnd();
        }
        result += QStringView(text).mid(last);
        text = result;
    }
    if (!scoped) {
        editor_->replaceAllText(text);
        return;
    }
    QTextCursor edit(editor_->document());
    edit.beginEditBlock();
    edit.setPosition(from);
    edit.setPosition(to, QTextCursor::KeepAnchor);
    edit.insertText(text);
    edit.endEditBlock();
    // 換掉整段後重新選住新的範圍 / Re-select the replaced span as the new scope.
    scope_ = QTextCursor(editor_->document());
    scope_.setPosition(from);
    scope_.setPosition(from + static_cast<int>(text.size()), QTextCursor::KeepAnchor);
    refreshMatches();
}

void FindBar::setInSelection(bool on) {
    scope_ = on && editor_ != nullptr && editor_->textCursor().hasSelection() ? editor_->textCursor() : QTextCursor();
    refreshMatches();
}

void FindBar::syncScope() {
    const bool valid = !scope_.isNull() && editor_ != nullptr && scope_.document() == editor_->document();
    scopeStart_ = valid ? scope_.selectionStart() : -1;
    scopeEnd_ = valid ? scope_.selectionEnd() : -1;
}

bool FindBar::inScope(qsizetype start, qsizetype end) const {
    return scopeStart_ < 0 || (start >= scopeStart_ && end <= scopeEnd_);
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
