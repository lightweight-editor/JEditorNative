#include "ui/DiffView.h"

#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QBitArray>
#include <QDialog>
#include <QFutureWatcher>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QSyntaxHighlighter>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <memory>

namespace je {
namespace {

constexpr int kWindowWidth = 900;
constexpr int kWindowHeight = 600;
constexpr int kRefreshMs = 180;
constexpr int kHighlightAlpha = 70;
constexpr int kSeenAlpha = 22;
constexpr int kCommentAlpha = 90;
constexpr int kMaxHighlightedLines = 4096;
constexpr int kMaxText = 1024 * 1024;
constexpr int kMaxLines = 30000;
constexpr int kContextLines = 3;
constexpr int kMinimumFold = 4;

/// 依行首字元上色：+ 新增、- 刪除、@@ 區段標頭、diff／index 等檔頭 / Colour by the first characters.
class DiffHighlighter : public QSyntaxHighlighter {
public:
    explicit DiffHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) {
        const Theme& theme = currentTheme();
        added_.setForeground(theme.vcsAdded.lighter());
        removed_.setForeground(theme.errorUnderline);
        hunk_.setForeground(theme.infoUnderline);
        header_.setForeground(theme.mutedForeground);
        header_.setFontWeight(QFont::Bold);
    }

protected:
    void highlightBlock(const QString& text) override {
        const QTextCharFormat* format = nullptr;
        if (text.startsWith(QStringLiteral("+++")) || text.startsWith(QStringLiteral("---"))
            || text.startsWith(QStringLiteral("diff ")) || text.startsWith(QStringLiteral("index "))) {
            format = &header_;
        } else if (text.startsWith(QStringLiteral("@@"))) {
            format = &hunk_;
        } else if (text.startsWith(u'+')) {
            format = &added_;
        } else if (text.startsWith(u'-')) {
            format = &removed_;
        }
        if (format != nullptr) {
            setFormat(0, static_cast<int>(text.size()), *format);
        }
    }

private:
    QTextCharFormat added_;
    QTextCharFormat removed_;
    QTextCharFormat hunk_;
    QTextCharFormat header_;
};

// Qt 量測區段高度時會排版每個區塊。略過隱藏行，才不會為了顯示幾行排版整份檔案。
// Qt measures each block when painting a range. Skip hidden lines to avoid laying out the whole file for a few visible rows.
class ReviewLayout final : public QPlainTextDocumentLayout {
public:
    using QPlainTextDocumentLayout::QPlainTextDocumentLayout;

    QRectF blockBoundingRect(const QTextBlock& block) const override {
        return block.isVisible() ? QPlainTextDocumentLayout::blockBoundingRect(block) : QRectF{};
    }
};

QPlainTextEdit* readOnlyView(QWidget* parent, bool foldable = false) {
    auto* view = new QPlainTextEdit(parent);
    if (foldable) {
        auto* document = new QTextDocument(view);
        document->setDocumentLayout(new ReviewLayout(document));
        view->setDocument(document);
    }
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setFont(editorFont());
    return view;
}

QWidget* titledColumn(const QString& title, QPlainTextEdit* view) {
    auto* column = new QWidget;
    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(column);
    label->setTextFormat(Qt::PlainText);
    label->setText(title);
    label->setToolTip(Qt::convertFromPlainText(title));
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(label);
    layout->addWidget(view, 1);
    return column;
}

QString plainText(const QPlainTextEdit* view) {
    // toPlainText 會把不斷行空格變成空格，套用變更時必須保留原字元。
    // toPlainText normalizes nonbreaking spaces. Keep them intact when applying a draft.
    return view->document()->toRawText().replace(QChar::ParagraphSeparator, u'\n');
}

/// 對齊後的兩邊，加上行號 / Both sides after aligning them, with line numbers.
struct AlignedView {
    TextComparison comparison;
    QList<SideBySideRow::Kind> kinds;
    QList<int> rightLines;
};

AlignedView alignRevisions(TextComparison comparison, std::optional<SpaceMeaning> ignoreSpace) {
    AlignedText aligned = alignTexts(comparison, ignoreSpace);
    const int digits = static_cast<int>(QString::number(aligned.rows.size()).size());
    const auto prefix = [digits](int line) {
        return line < 0 ? QString(digits + 1, u' ') : QStringLiteral("%1 ").arg(line + 1, digits);
    };
    AlignedView view;
    view.comparison.hunks = std::move(aligned.hunks);
    view.comparison.coarse = comparison.coarse;
    for (const SideBySideRow& row : std::as_const(aligned.rows)) {
        view.comparison.left.append(prefix(row.leftLine) + row.left);
        view.comparison.right.append(prefix(row.rightLine) + row.right);
        view.kinds.append(row.kind);
        view.rightLines.append(row.rightLine);
    }
    return view;
}

QColor rowColor(SideBySideRow::Kind kind, bool seen) {
    const Theme& theme = currentTheme();
    QColor color = kind == SideBySideRow::Kind::Added ? theme.vcsAdded : kind == SideBySideRow::Kind::Removed ? theme.vcsDeleted : theme.vcsModified;
    color.setAlpha(seen || kind == SideBySideRow::Kind::Space ? kSeenAlpha : kHighlightAlpha);
    return color;
}

/// kinds 是對齊後每一列的種類；草稿沒有對齊，是空的 / kinds holds the kind of each aligned row, and is empty for a draft, which is not aligned.
void highlight(QPlainTextEdit* view, const QList<DiffHunk>& hunks, bool left, const QList<SideBySideRow::Kind>& kinds, const QSet<int>& seen) {
    QList<QTextEdit::ExtraSelection> selections;
    int index = -1;
    for (const auto& hunk : hunks) {
        const bool isSeen = seen.contains(++index);
        const int start = left ? hunk.baseStart : hunk.currentStart;
        const int count = left ? hunk.baseCount : hunk.currentCount;
        for (int i = 0; i < count && selections.size() < kMaxHighlightedLines; ++i) {
            const auto kind = !kinds.isEmpty()          ? kinds.at(start + i)
                              : i >= hunk.baseCount    ? SideBySideRow::Kind::Added
                              : i >= hunk.currentCount ? SideBySideRow::Kind::Removed
                                                       : SideBySideRow::Kind::Changed;
            if (kind == SideBySideRow::Kind::Same) {
                continue;
            }
            QTextEdit::ExtraSelection selection;
            selection.cursor = QTextCursor(view->document()->findBlockByNumber(start + i));
            selection.format.setBackground(rowColor(kind, isSeen));
            selection.format.setProperty(QTextFormat::FullWidthSelection, true);
            selections.append(selection);
        }
    }
    view->setExtraSelections(selections);
}

void addShortcut(QWidget* parent, const QKeySequence& keys, const std::function<void()>& action) {
    auto* shortcut = new QShortcut(keys, parent);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(shortcut, &QShortcut::activated, parent, action);
}

QToolButton* settingsButton(QWidget* parent, QPlainTextEdit* left, QPlainTextEdit* right) {
    auto* button = new QToolButton(parent);
    button->setText(QObject::tr("Diff Settings"));
    button->setToolTip(button->text() + QStringLiteral("  Ctrl+Shift+D"));
    auto* menu = new QMenu(button);
    button->setMenu(menu);
    button->setPopupMode(QToolButton::InstantPopup);
    addShortcut(parent, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D), [button, menu] {
        menu->popup(button->mapToGlobal(button->rect().bottomLeft()));
    });
    auto* sync = menu->addAction(QObject::tr("Synchronize Scrolling"));
    sync->setCheckable(true);
    sync->setChecked(true);
    for (auto* from : {left, right}) {
        auto* to = from == left ? right : left;
        for (auto* bar : {from->verticalScrollBar(), from->horizontalScrollBar()}) {
            auto* other = bar->orientation() == Qt::Vertical ? to->verticalScrollBar() : to->horizontalScrollBar();
            QObject::connect(bar, &QScrollBar::valueChanged, other, [sync, other](int value) {
                if (sync->isChecked()) {
                    other->setValue(value);
                }
            });
        }
    }
    auto* spaces = menu->addAction(QObject::tr("Show Whitespaces"));
    spaces->setCheckable(true);
    auto* wrap = menu->addAction(QObject::tr("Soft Wraps"));
    wrap->setCheckable(true);
    for (auto* view : {left, right}) {
        QObject::connect(spaces, &QAction::toggled, view, [view](bool show) {
            auto option = view->document()->defaultTextOption();
            auto flags = option.flags();
            flags.setFlag(QTextOption::ShowTabsAndSpaces, show);
            option.setFlags(flags);
            view->document()->setDefaultTextOption(option);
        });
        QObject::connect(wrap, &QAction::toggled, view, [view](bool on) {
            view->setLineWrapMode(on ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        });
    }
    return button;
}

}  // namespace

DiffView::DiffView(QWidget* parent, const QString& leftTitle, const QString& leftText, const QString& rightTitle,
                   const QString& rightText, Mode mode, std::optional<SpaceMeaning> ignoreSpace)
    : QWidget(parent), left_(readOnlyView(this, mode == Mode::Revisions)), right_(readOnlyView(this, mode == Mode::Revisions)),
      accept_(new QPushButton(tr("Accept Left Side"), this)), next_(new QPushButton(tr("Next Difference"), this)),
      previous_(new QPushButton(tr("Previous Difference"), this)), status_(new QLabel(this)), timer_(new QTimer(this)), mode_(mode),
      ignoreSpace_(ignoreSpace) {
    configureToolbar();
    auto* splitter = new QSplitter(this);
    splitter->addWidget(titledColumn(leftTitle, left_));
    splitter->addWidget(titledColumn(rightTitle, right_));
    layout()->addWidget(splitter);
    left_->setObjectName("diffLeft");
    right_->setObjectName("diffRight");
    if (leftText.size() > kMaxText || rightText.size() > kMaxText
        || leftText.count(u'\n') > kMaxLines || rightText.count(u'\n') > kMaxLines) {
        status_->setText(tr("This comparison is too large to preview."));
        return;
    }
    if (mode_ == Mode::Draft) {
        left_->setPlainText(leftText);
        right_->setPlainText(rightText);
        timer_->setSingleShot(true);
        connect(timer_, &QTimer::timeout, this, [this] { startComparison(); });
        right_->setReadOnly(false);
        connect(right_, &QPlainTextEdit::textChanged, this, [this] {
            timer_->start(kRefreshMs);
            updateActions();
        });
    }
    for (auto* view : {left_, right_}) {
        connect(view, &QPlainTextEdit::cursorPositionChanged, this, [this, view] { trackCursor(view); });
    }
    startComparison(leftText, rightText);
}

void DiffView::configureToolbar() {
    auto* toolbar = new QHBoxLayout;
    auto* box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->addLayout(toolbar);
    for (auto* button : {previous_, next_, accept_}) {
        button->setAutoDefault(false);
        toolbar->addWidget(button);
    }
    toolbar->addWidget(status_, 1);
    toolbar->addWidget(settingsButton(this, left_, right_));
    connect(previous_, &QPushButton::clicked, this, [this] { selectHunk(current_ - 1); });
    connect(next_, &QPushButton::clicked, this, [this] { selectHunk(current_ + 1); });
    accept_->setObjectName("acceptLeft");
    accept_->setVisible(mode_ == Mode::Draft);
    if (mode_ == Mode::Draft) {
        accept_->setToolTip(tr("Replace this block in the draft") + QStringLiteral("  Ctrl+Alt+R"));
        connect(accept_, &QPushButton::clicked, this, [this] { acceptLeft(); });
        addShortcut(this, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R), [this] { accept_->click(); });
    }
    addShortcut(this, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), [this] {
        (right_->hasFocus() ? left_ : right_)->setFocus(Qt::ShortcutFocusReason);
    });
    updateActions();
}

QString DiffView::draftText() const {
    return plainText(right_);
}

void DiffView::startComparison(const QString& initialLeft, const QString& initialRight) {
    if (running_) {
        return;
    }
    if (right_->document()->characterCount() > kMaxText + 1 || right_->blockCount() > kMaxLines + 1) {
        comparison_ = {};
        updateActions();
        status_->setText(tr("This comparison is too large to preview."));
        return;
    }
    const int revision = right_->document()->revision();
    running_ = true;
    updateActions();
    auto* watcher = new QFutureWatcher<AlignedView>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, revision] {
        watcher->deleteLater();
        if (revision != right_->document()->revision()) {
            running_ = false;
            timer_->start(kRefreshMs);
            return;
        }
        const bool first = comparison_.left.isEmpty();
        AlignedView view = watcher->result();
        comparison_ = std::move(view.comparison);
        kinds_ = std::move(view.kinds);
        rightLines_ = std::move(view.rightLines);
        showChanges(first);
    });
    // 唯讀版本只需排版一次，等背景對齊完成再顯示。
    // Avoid laying out each revision twice by rendering it only after alignment.
    const bool first = comparison_.left.isEmpty() && mode_ == Mode::Revisions;
    watcher->setFuture(QtConcurrent::run([left = first ? initialLeft : plainText(left_),
                                          right = first ? initialRight : draftText(), mode = mode_, ignoreSpace = ignoreSpace_] {
        auto diff = compareText(left, right);
        return mode == Mode::Draft ? AlignedView{std::move(diff), {}, {}} : alignRevisions(std::move(diff), ignoreSpace);
    }));
}

void DiffView::showChanges(bool first) {
    const bool aligned = mode_ == Mode::Revisions;
    if (aligned) {
        left_->setPlainText(comparison_.left.join(u'\n'));
        right_->setPlainText(comparison_.right.join(u'\n'));
    }
    paintHunks();
    running_ = false;
    if (first && !comparison_.hunks.isEmpty()) {
        selectHunk(firstHunk_);
    } else {
        trackCursor(right_);
    }
    if (foldUnchanged_) {
        foldContext();
    }
}

void DiffView::paintHunks() {
    highlight(left_, comparison_.hunks, true, kinds_, seen_);
    highlight(right_, comparison_.hunks, false, kinds_, seen_);
    paintLines(hinted_, currentTheme().warningUnderline);
    // 自己寫的意見蓋過提示 / A comment the reader wrote covers a hint.
    paintLines(commented_, currentTheme().accent);
}

void DiffView::paintLines(const QSet<int>& rightLines, QColor color) {
    if (rightLines.isEmpty()) {
        return;
    }
    QList<QTextEdit::ExtraSelection> selections = right_->extraSelections();
    color.setAlpha(kCommentAlpha);
    for (int row = 0; row < rightLines_.size(); ++row) {
        if (rightLines_.at(row) >= 0 && rightLines.contains(rightLines_.at(row))) {
            QTextEdit::ExtraSelection selection;
            selection.cursor = QTextCursor(right_->document()->findBlockByNumber(row));
            selection.format.setBackground(color);
            selection.format.setProperty(QTextFormat::FullWidthSelection, true);
            selections.append(selection);
        }
    }
    right_->setExtraSelections(selections);
}

void DiffView::useExternalNavigation(int firstHunk) {
    firstHunk_ = firstHunk;
    previous_->hide();
    next_->hide();
    // 唯讀時 Qt 只讓滑鼠選取；用鍵盤也要能選幾行來寫意見 / A read-only view lets only the mouse select, but lines to comment on are chosen from the
    // keyboard too.
    for (QPlainTextEdit* view : {left_, right_}) {
        view->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        connect(view, &QPlainTextEdit::selectionChanged, this, [this, view] { revealSelection(view); });
        connect(view, &QPlainTextEdit::updateRequest, this, [this, view] {
            if (!folds_.isEmpty() && !layingOut_) {
                placeButtons(view);
            }
        });
    }
}

void DiffView::setFoldUnchanged(bool enabled) {
    if (mode_ != Mode::Revisions || foldUnchanged_ == enabled) {
        return;
    }
    foldUnchanged_ = enabled;
    if (enabled) {
        foldContext();
    } else {
        reveal(0, static_cast<int>(kinds_.size()));
    }
    (left_->hasFocus() ? left_ : right_)->ensureCursorVisible();
}

void DiffView::foldContext() {
    if (comparison_.hunks.isEmpty()) {
        return;
    }
    const int count = static_cast<int>(kinds_.size());
    QBitArray keep(count);
    for (const DiffHunk& hunk : std::as_const(comparison_.hunks)) {
        keep.fill(true, std::max(0, hunk.currentStart - kContextLines), std::min(count, hunk.currentStart + hunk.currentCount + kContextLines));
    }
    for (auto* view : {left_, right_}) {
        const QTextCursor cursor = view->textCursor();
        keep.fill(true, view->document()->findBlock(cursor.selectionStart()).blockNumber(),
                  view->document()->findBlock(cursor.selectionEnd()).blockNumber() + 1);
    }
    folds_.clear();
    int first = 0;
    for (int row = 0; row <= count; ++row) {
        if (row < count && !keep.testBit(row) && !commented_.contains(rightLines_.at(row)) && !hinted_.contains(rightLines_.at(row))) {
            continue;
        }
        if (row - first >= kMinimumFold) {
            folds_.append(Fold{first, row - 1});
        }
        first = row + 1;
    }
    applyFolds();
    right_->centerCursor();
}

void DiffView::reveal(int first, int last) {
    if (folds_.removeIf([first, last](const Fold& fold) { return fold.first <= last && first <= fold.last; })) {
        applyFolds();
    }
}

void DiffView::revealSelection(const QPlainTextEdit* view) {
    if (!folds_.isEmpty()) {
        const QTextCursor cursor = view->textCursor();
        reveal(view->document()->findBlock(cursor.selectionStart()).blockNumber(), view->document()->findBlock(cursor.selectionEnd()).blockNumber());
    }
}

void DiffView::revealMarks(const QSet<int>& lines) {
    if (!lines.isEmpty() && folds_.removeIf([this, &lines](const Fold& fold) {
            for (int row = fold.first; row <= fold.last; ++row) {
                if (lines.contains(rightLines_.at(row))) {
                    return true;
                }
            }
            return false;
        })) {
        applyFolds();
    }
}

void DiffView::applyFolds() {
    // 摺疊只改版面，第一列留給展開按鈕，選取與意見仍用原本的列號。
    // Only change the layout. The first row hosts the button and all selection and comment indices stay intact.
    QScopedValueRollback guard(layingOut_, true);
    for (auto* view : {left_, right_}) {
        auto fold = folds_.cbegin();
        QTextDocument* document = view->document();
        int start = -1;
        int end = 0;
        for (QTextBlock block = document->firstBlock(); block.isValid(); block = block.next()) {
            const int row = block.blockNumber();
            if (fold != folds_.cend() && row > fold->last) {
                ++fold;
            }
            const bool visible = fold == folds_.cend() || row <= fold->first;
            if (block.isVisible() != visible) {
                block.setVisible(visible);
                block.setLineCount(visible ? std::max(1, block.layout()->lineCount()) : 0);
                start = start < 0 ? block.position() : start;
                end = block.position() + block.length();
            }
        }
        if (start >= 0) {
            document->markContentsDirty(start, end - start);
        }
        placeButtons(view);
        view->viewport()->update();
    }
}

void DiffView::placeButtons(QPlainTextEdit* view) {
    QScopedValueRollback guard(layingOut_, true);
    QWidget* viewport = view->viewport();
    // 只為看得到的區段配置按鈕，捲動時重用 / Reuse buttons as folds scroll through the viewport.
    const auto buttons = viewport->findChildren<QToolButton*>(QStringLiteral("expandDiffLines"), Qt::FindDirectChildrenOnly);
    const int top = view->cursorForPosition({0, 0}).blockNumber();
    int used = 0;
    for (const Fold& fold : std::as_const(folds_)) {
        if (fold.first < top) {
            continue;
        }
        QTextCursor cursor(view->document()->findBlockByNumber(fold.first));
        const int y = view->cursorRect(cursor).top();
        if (y >= viewport->height()) {
            break;
        }
        auto* button = buttons.value(used++);
        if (!button) {
            button = new QToolButton(viewport);
            button->setObjectName(QStringLiteral("expandDiffLines"));
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            button->setAutoFillBackground(true);
            button->setFocusPolicy(Qt::NoFocus);
            connect(button, &QToolButton::clicked, this, [this, button] {
                const int first = button->property("row").toInt();
                reveal(first, first);
            });
        }
        cursor.movePosition(QTextCursor::EndOfBlock);
        button->setGeometry(0, y, viewport->width(), view->cursorRect(cursor).bottom() - y + 1);
        button->setProperty("row", fold.first);
        button->setText(tr("Expand %1 lines").arg(fold.last - fold.first + 1));
        button->show();
    }
    for (; used < buttons.size(); ++used) {
        buttons.at(used)->hide();
    }
}

void DiffView::setSeen(const QSet<int>& seen) {
    if (seen_ != seen) {
        seen_ = seen;
        paintHunks();
    }
}

int DiffView::rightLineAtCursor() const {
    return rightLines_.value(right_->textCursor().blockNumber(), -1);
}

std::optional<DiffView::Lines> DiffView::selectedLines() const {
    const QPlainTextEdit* view = left_->hasFocus() ? left_ : right_;
    const QTextCursor cursor = view->textCursor();
    const QTextBlock end = view->document()->findBlock(cursor.selectionEnd());
    const int first = view->document()->findBlock(cursor.selectionStart()).blockNumber();
    // 選到下一行的開頭時，那一行不算 / A selection that ends at the start of a line does not include that line.
    const int last = std::max(first, end.blockNumber() - (cursor.hasSelection() && cursor.selectionEnd() == end.position() ? 1 : 0));
    if (first < 0 || last >= rightLines_.size()) {
        return std::nullopt;
    }
    // 每一列前面都有行號和一個空白 / Every row starts with its line number and a space.
    const auto prefix = QString::number(rightLines_.size()).size() + 1;
    QStringList written;
    QStringList deleted;
    int number = -1;
    for (int row = first; row <= last; ++row) {
        if (rightLines_.at(row) >= 0) {
            number = number < 0 ? rightLines_.at(row) : number;
            written.append(comparison_.right.value(row).mid(prefix));
        } else {
            deleted.append(comparison_.left.value(row).mid(prefix));
        }
    }
    if (number >= 0) {
        return Lines{number, static_cast<int>(written.size()), written.join(u'\n'), false};
    }
    number = 0;
    for (int before = first; before >= 0; --before) {
        if (rightLines_.at(before) >= 0) {
            number = rightLines_.at(before) + 1;
            break;
        }
    }
    return Lines{number, static_cast<int>(deleted.size()), deleted.join(u'\n'), true};
}

void DiffView::setCommented(const QSet<int>& rightLines) {
    if (commented_ != rightLines) {
        commented_ = rightLines;
        revealMarks(rightLines);
        paintHunks();
    }
}

void DiffView::setHinted(const QSet<int>& rightLines) {
    if (hinted_ != rightLines) {
        hinted_ = rightLines;
        revealMarks(rightLines);
        paintHunks();
    }
}

void DiffView::showRightLine(int line) {
    if (const auto row = rightLines_.indexOf(line); row >= 0) {
        reveal(static_cast<int>(row), static_cast<int>(row));
        right_->setTextCursor(QTextCursor(right_->document()->findBlockByNumber(static_cast<int>(row))));
        right_->centerCursor();
    }
}

void DiffView::selectHunk(int index) {
    const int count = static_cast<int>(comparison_.hunks.size());
    if (count == 0) {
        // 比對還沒完成，完成後就到這裡 / The comparison is still running and goes here once it is done.
        firstHunk_ = std::max(index, 0);
        return;
    }
    current_ = index < 0 ? count - 1 : index % count;
    const auto& hunk = comparison_.hunks.at(current_);
    for (auto* view : {left_, right_}) {
        const QSignalBlocker stop(view);
        const int target = view == left_ ? hunk.baseStart : hunk.currentStart;
        view->setTextCursor(QTextCursor(view->document()->findBlockByNumber(std::min(target, view->blockCount() - 1))));
        view->centerCursor();
    }
    updateActions();
}

void DiffView::trackCursor(const QPlainTextEdit* view) {
    if (running_ || timer_->isActive()) {
        return;
    }
    revealSelection(view);
    const int line = view->textCursor().blockNumber();
    current_ = -1;
    for (int i = 0; i < comparison_.hunks.size(); ++i) {
        const auto& hunk = comparison_.hunks.at(i);
        const int start = view == left_ ? hunk.baseStart : hunk.currentStart;
        const int count = view == left_ ? hunk.baseCount : hunk.currentCount;
        const int length = mode_ == Mode::Revisions ? std::max(hunk.baseCount, hunk.currentCount) : count;
        if (line >= start && line < start + std::max(1, length)) {
            current_ = i;
            break;
        }
    }
    updateActions();
}

void DiffView::updateActions() {
    const bool ready = !running_ && !timer_->isActive();
    const int count = static_cast<int>(comparison_.hunks.size());
    accept_->setEnabled(ready && current_ >= 0 && current_ < count);
    next_->setEnabled(ready && count > 0);
    previous_->setEnabled(next_->isEnabled());
    status_->setText(!ready ? tr("Comparing…") : count == 0 ? tr("No changes")
                     : comparison_.coarse ? tr("Large change grouped into one block")
                     : current_ < 0 ? tr("%1 differences").arg(count) : tr("Difference %1 of %2").arg(current_ + 1).arg(count));
    if (ready && onCurrentChanged) {
        onCurrentChanged();
    }
}

void DiffView::acceptLeft() {
    if (!accept_->isEnabled() || right_->isReadOnly()) {
        return;
    }
    const auto& hunk = comparison_.hunks.at(current_);
    const QString text = revertHunk(comparison_.left, comparison_.right, hunk).join(u'\n');
    QTextCursor cursor(right_->document());
    cursor.beginEditBlock();
    cursor.select(QTextCursor::Document);
    cursor.insertText(text);
    cursor.endEditBlock();
    right_->setTextCursor(QTextCursor(right_->document()->findBlockByNumber(std::min(hunk.currentStart, right_->blockCount() - 1))));
    right_->setFocus();
}

void showSideBySideDiff(QWidget* parent, const QString& title, const QString& leftTitle, const QString& leftText,
                        const QString& rightTitle, const QString& rightText, const QString& unifiedText) {
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->resize(scaled(kWindowWidth), scaled(kWindowHeight));
    auto* tabs = new QTabWidget(dialog);
    tabs->setDocumentMode(true);
    tabs->addTab(new DiffView(tabs, leftTitle, leftText, rightTitle, rightText, DiffView::Mode::Revisions), QObject::tr("Side by Side"));
    if (!unifiedText.isEmpty()) {
        QPlainTextEdit* unified = readOnlyView(tabs);
        new DiffHighlighter(unified->document());
        unified->setPlainText(unifiedText);
        tabs->addTab(unified, QObject::tr("Unified"));
    }
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tabs);
    dialog->show();
}

void showDiffWindow(QWidget* parent, const QString& title, const QString& diffText) {
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->resize(scaled(kWindowWidth), scaled(kWindowHeight));
    auto* view = new QPlainTextEdit(dialog);
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setFont(editorFont());
    new DiffHighlighter(view->document());
    view->setPlainText(diffText.isEmpty() ? QObject::tr("No changes") : diffText);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(view);
    dialog->show();
}

}  // namespace je
