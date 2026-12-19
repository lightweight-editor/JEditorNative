#include "ui/MergeDialog.h"

#include "core/GitRepository.h"
#include "ui/ConflictsDialog.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTextBlock>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace je {

namespace {

constexpr int kWindowWidth = 1200;
constexpr int kWindowHeight = 700;
constexpr int kHighlightAlpha = 70;
constexpr int kCurrentAlpha = 130;
constexpr int kResolvedAlpha = 30;
constexpr int kMaxHighlightedLines = 4096;

using Kind = MergeChunk::Kind;

QPlainTextEdit* textView(QWidget* parent, const QString& name) {
    auto* view = new QPlainTextEdit(parent);
    view->setObjectName(name);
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
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(label);
    layout->addWidget(view, 1);
    return column;
}

QPushButton* toolButton(QWidget* parent, const QString& text, const QString& name) {
    auto* button = new QPushButton(text, parent);
    button->setObjectName(name);
    button->setAutoDefault(false);
    return button;
}

void addShortcut(QWidget* parent, const QKeySequence& keys, QPushButton* button) {
    auto* shortcut = new QShortcut(keys, parent);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(shortcut, &QShortcut::activated, button, &QPushButton::click);
    button->setToolTip(button->text() + QStringLiteral("  ") + keys.toString(QKeySequence::NativeText));
}

// 以行為單位替換文件的一段；空範圍是插入，空內容是刪除整行（連同一個換行）。
// Replace a range of whole lines; an empty range inserts, empty content removes the lines with one separator.
void replaceLines(QTextDocument* document, int start, int count, const QStringList& lines) {
    QTextCursor cursor(document);
    const QString text = lines.join(u'\n');
    if (count > 0) {
        const QTextBlock first = document->findBlockByNumber(start);
        const QTextBlock last = document->findBlockByNumber(start + count - 1);
        int from = first.position();
        int to = last.position() + last.length() - 1;
        if (lines.isEmpty() && last.next().isValid()) {
            ++to;
        } else if (lines.isEmpty() && first.previous().isValid()) {
            --from;
        }
        cursor.setPosition(from);
        cursor.setPosition(to, QTextCursor::KeepAnchor);
        cursor.insertText(text);
    } else if (!lines.isEmpty() && start < document->blockCount()) {
        cursor.setPosition(document->findBlockByNumber(start).position());
        cursor.insertText(text + u'\n');
    } else if (!lines.isEmpty()) {
        cursor.movePosition(QTextCursor::End);
        cursor.insertText(u'\n' + text);
    }
}

void moveTo(QPlainTextEdit* view, int line) {
    const QSignalBlocker quiet(view);
    const QTextBlock block = view->document()->findBlockByNumber(std::clamp(line, 0, view->blockCount() - 1));
    view->setTextCursor(QTextCursor(block));
    view->centerCursor();
}

// 依那一邊的改法上色：衝突、新增、刪除或修改 / Colour by what the side did: conflict, addition, deletion or change.
QColor colourFor(const MergeChunk& chunk, const QStringList& side) {
    const Theme& theme = currentTheme();
    if (chunk.kind == Kind::Conflict) {
        return theme.errorUnderline;
    }
    return chunk.base.isEmpty() ? theme.vcsAdded : side.isEmpty() ? theme.vcsDeleted : theme.vcsModified;
}

void addLines(QList<QTextEdit::ExtraSelection>& selections, const QPlainTextEdit* view, int start, qsizetype count,
              QColor colour, int alpha) {
    colour.setAlpha(alpha);
    for (int i = 0; i < count && selections.size() < kMaxHighlightedLines; ++i) {
        const QTextBlock block = view->document()->findBlockByNumber(start + i);
        if (!block.isValid()) {
            return;
        }
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(block);
        selection.format.setBackground(colour);
        selection.format.setProperty(QTextFormat::FullWidthSelection, true);
        selections.append(selection);
    }
}

}  // namespace

MergeDialog::MergeDialog(QWidget* parent, GitRepository* repository, const QString& relativePath, SaveAll saveAll)
    : QDialog(parent),
      repository_(repository),
      path_(relativePath),
      saveAll_(std::move(saveAll)),
      left_(textView(this, QStringLiteral("mergeYours"))),
      result_(textView(this, QStringLiteral("mergeResult"))),
      right_(textView(this, QStringLiteral("mergeTheirs"))),
      status_(new QLabel(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("mergeDialog");
    setWindowTitle(tr("Merge Revisions for %1").arg(path_));
    resize(scaled(kWindowWidth), scaled(kWindowHeight));
    const QString branch = repository_->status().branch;
    auto* splitter = new QSplitter(this);
    splitter->addWidget(titledColumn(branch.isEmpty() ? tr("Yours") : tr("Yours (%1)").arg(branch), left_));
    splitter->addWidget(titledColumn(tr("Result"), result_));
    splitter->addWidget(titledColumn(tr("Theirs"), right_));
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(buildToolbar());
    layout->addWidget(splitter, 1);
    layout->addWidget(buildButtons());
    connect(result_->document(), &QTextDocument::contentsChange, this,
            [this](int position, int, int) { onContentsChange(position); });
    connect(result_, &QPlainTextEdit::cursorPositionChanged, this, &MergeDialog::trackCursor);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &MergeDialog::highlight);
    connect(repository_, &GitRepository::rootChanged, this, [this] { QDialog::reject(); });
    refreshView();
    load();
}

MergeDialog* MergeDialog::showFor(QWidget* window, GitRepository* repository, const QString& relativePath,
                                  const SaveAll& saveAll) {
    for (auto* open : window->findChildren<MergeDialog*>(Qt::FindDirectChildrenOnly)) {
        if (open->relativePath() == relativePath) {
            open->raise();
            open->activateWindow();
            return open;
        }
    }
    auto* dialog = new MergeDialog(window, repository, relativePath, saveAll);
    dialog->show();
    return dialog;
}

QWidget* MergeDialog::buildToolbar() {
    auto* bar = new QWidget(this);
    previous_ = toolButton(bar, tr("Previous Conflict"), QStringLiteral("previousConflict"));
    next_ = toolButton(bar, tr("Next Conflict"), QStringLiteral("nextConflict"));
    acceptLeft_ = toolButton(bar, tr("Accept Left"), QStringLiteral("acceptLeft"));
    acceptRight_ = toolButton(bar, tr("Accept Right"), QStringLiteral("acceptRight"));
    acceptBoth_ = toolButton(bar, tr("Accept Both"), QStringLiteral("acceptBoth"));
    ignore_ = toolButton(bar, tr("Ignore"), QStringLiteral("ignoreChange"));
    nonConflicting_ = toolButton(bar, tr("Apply All Non-Conflicting Changes"), QStringLiteral("applyNonConflicting"));
    // PyCharm 的差異檢視以 F7／Shift+F7 在變更之間移動 / PyCharm's diff viewers move between changes with F7 / Shift+F7.
    addShortcut(this, QKeySequence(Qt::Key_F7), next_);
    addShortcut(this, QKeySequence(Qt::SHIFT | Qt::Key_F7), previous_);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);
    for (QPushButton* button : {previous_, next_, acceptLeft_, acceptRight_, acceptBoth_, ignore_, nonConflicting_}) {
        row->addWidget(button);
    }
    row->addWidget(status_, 1);
    connect(previous_, &QPushButton::clicked, this, [this] { selectConflict(-1); });
    connect(next_, &QPushButton::clicked, this, [this] { selectConflict(1); });
    connect(acceptLeft_, &QPushButton::clicked, this, [this] { resolveCurrent(Choice::Left); });
    connect(acceptRight_, &QPushButton::clicked, this, [this] { resolveCurrent(Choice::Right); });
    connect(acceptBoth_, &QPushButton::clicked, this, [this] { resolveCurrent(Choice::Both); });
    connect(ignore_, &QPushButton::clicked, this, [this] { resolveCurrent(Choice::Ignore); });
    connect(nonConflicting_, &QPushButton::clicked, this, &MergeDialog::applyNonConflicting);
    return bar;
}

QWidget* MergeDialog::buildButtons() {
    auto* row = new QWidget(this);
    wholeYours_ = toolButton(row, tr("Accept Yours"), QStringLiteral("acceptYoursFile"));
    wholeTheirs_ = toolButton(row, tr("Accept Theirs"), QStringLiteral("acceptTheirsFile"));
    wholeYours_->setToolTip(tr("Resolve the whole file with your version"));
    wholeTheirs_->setToolTip(tr("Resolve the whole file with their version"));
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel, row);
    apply_ = box->addButton(tr("Apply"), QDialogButtonBox::ApplyRole);
    apply_->setObjectName("applyMerge");
    apply_->setAutoDefault(false);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(wholeYours_);
    layout->addWidget(wholeTheirs_);
    layout->addStretch(1);
    layout->addWidget(box);
    connect(wholeYours_, &QPushButton::clicked, this, [this] { resolveWhole(ConflictSide::Yours); });
    connect(wholeTheirs_, &QPushButton::clicked, this, [this] { resolveWhole(ConflictSide::Theirs); });
    connect(apply_, &QPushButton::clicked, this, &MergeDialog::apply);
    connect(box, &QDialogButtonBox::rejected, this, &MergeDialog::reject);
    return row;
}

void MergeDialog::load() {
    status_->setText(tr("Loading…"));
    struct Loaded {
        MergeVersions versions;
        ThreeWayMerge merge;
    };
    auto loaded = std::make_shared<Loaded>();
    // 讀取三個版本與計算合併都在背景執行 / Reading the versions and computing the merge both run in the background.
    repository_->runTask(GitRepository::Lane::Read, this, [path = path_, loaded](const GitContext& ctx) {
        loaded->versions = loadMergeVersions(ctx, path);
        if (loaded->versions.error.isEmpty()) {
            loaded->merge = mergeThreeWay(loaded->versions.base, loaded->versions.yours, loaded->versions.theirs);
        }
    }, [this, loaded] {
        merge_ = std::move(loaded->merge);
        showMerge(loaded->versions);
    });
}

void MergeDialog::showMerge(const MergeVersions& versions) {
    if (!versions.error.isEmpty()) {
        status_->setText(versions.error);
        refreshView();
        return;
    }
    crlf_ = versions.crlf;
    QStringList initial;
    chunks_.clear();
    for (const MergeChunk& chunk : std::as_const(merge_.chunks)) {
        // 結果從共同祖先開始，未變更的段落本來就算已解決 / The result starts as the ancestor; unchanged chunks count as resolved.
        chunks_.append({static_cast<int>(initial.size()), static_cast<int>(chunk.base.size()), !chunk.changed()});
        initial.append(chunk.base);
    }
    applying_ = true;
    left_->setPlainText(versions.yours);
    right_->setPlainText(versions.theirs);
    result_->setPlainText(initial.join(u'\n'));
    applying_ = false;
    blockCount_ = result_->blockCount();
    result_->setReadOnly(false);
    result_->document()->setModified(false);
    loaded_ = true;
    const QList<int> targets = navigable();
    if (targets.isEmpty()) {
        refreshView();
    } else {
        selectChunk(targets.first());
    }
}

QString MergeDialog::resultText() const {
    // toPlainText 會把不斷行空格換掉，寫回檔案時要保留原字元 / toPlainText normalizes nonbreaking spaces; keep them.
    return result_->document()->toRawText().replace(QChar::ParagraphSeparator, u'\n');
}

int MergeDialog::unresolvedCount() const {
    return static_cast<int>(std::count_if(chunks_.cbegin(), chunks_.cend(), [](const Chunk& chunk) { return !chunk.resolved; }));
}

QList<int> MergeDialog::navigable() const {
    QList<int> conflicts;
    QList<int> changes;
    for (int i = 0; i < merge_.chunks.size(); ++i) {
        const MergeChunk& chunk = merge_.chunks.at(i);
        if (chunk.kind == Kind::Conflict) {
            conflicts.append(i);
        } else if (chunk.changed()) {
            changes.append(i);
        }
    }
    // 沒有衝突時改在一般變更之間移動 / Without conflicts, move between the ordinary changes instead.
    return conflicts.isEmpty() ? changes : conflicts;
}

void MergeDialog::selectConflict(int direction) {
    const QList<int> targets = navigable();
    if (!loaded_ || targets.isEmpty()) {
        return;
    }
    int pick = direction > 0 ? targets.first() : targets.last();
    if (direction > 0) {
        const auto after = std::find_if(targets.cbegin(), targets.cend(), [this](int index) { return index > current_; });
        pick = after != targets.cend() ? *after : pick;
    } else {
        const auto before = std::find_if(targets.crbegin(), targets.crend(), [this](int index) { return index < current_; });
        pick = before != targets.crend() ? *before : pick;
    }
    selectChunk(pick);
}

void MergeDialog::selectChunk(int index) {
    current_ = index;
    const MergeChunk& chunk = merge_.chunks.at(index);
    moveTo(left_, chunk.yoursStart);
    moveTo(right_, chunk.theirsStart);
    moveTo(result_, chunks_.at(index).start);
    refreshView();
}

void MergeDialog::trackCursor() {
    if (!loaded_ || applying_) {
        return;
    }
    const int line = result_->textCursor().blockNumber();
    for (int i = 0; i < chunks_.size(); ++i) {
        const Chunk& chunk = chunks_.at(i);
        const bool inside = (line >= chunk.start && line < chunk.start + chunk.count) || (chunk.count == 0 && line == chunk.start);
        if (!inside || !merge_.chunks.at(i).changed()) {
            continue;
        }
        if (i != current_) {
            current_ = i;
            moveTo(left_, merge_.chunks.at(i).yoursStart);
            moveTo(right_, merge_.chunks.at(i).theirsStart);
            refreshView();
        }
        return;
    }
}

void MergeDialog::edit(const std::function<void()>& change) {
    // 一次編輯一個復原步驟；contentsChange 在最外層編輯結束時才發出，所以整段都要略過
    // One undo step per action; contentsChange fires when the outermost block ends, so skip it throughout.
    applying_ = true;
    QTextCursor group(result_->document());
    group.beginEditBlock();
    change();
    group.endEditBlock();
    applying_ = false;
    blockCount_ = result_->blockCount();
    refreshView();
}

void MergeDialog::replaceChunk(int index, const QStringList& lines) {
    Chunk& chunk = chunks_[index];
    replaceLines(result_->document(), chunk.start, chunk.count, lines);
    const int delta = static_cast<int>(lines.size()) - chunk.count;
    chunk.count = static_cast<int>(lines.size());
    chunk.resolved = true;
    for (int i = index + 1; i < chunks_.size(); ++i) {
        chunks_[i].start += delta;
    }
}

void MergeDialog::onContentsChange(int position) {
    if (!loaded_ || applying_) {
        return;
    }
    // 使用者直接編輯：依行數變化平移後面的段落，改到的段落跟著伸縮
    // A direct edit: shift later chunks by the change in line count and stretch the chunk it touched.
    const int blocks = result_->blockCount();
    const int delta = blocks - blockCount_;
    blockCount_ = blocks;
    const int line = result_->document()->findBlock(position).blockNumber();
    int floor = 0;
    for (Chunk& chunk : chunks_) {
        if (chunk.start > line) {
            chunk.start += delta;
        } else if (line < chunk.start + chunk.count || (chunk.count == 0 && line == chunk.start)) {
            chunk.count = std::max(0, chunk.count + delta);
        }
        chunk.start = std::clamp(chunk.start, floor, blocks);
        chunk.count = std::clamp(chunk.count, 0, blocks - chunk.start);
        floor = chunk.start + chunk.count;
    }
    refreshView();
}

void MergeDialog::resolveCurrent(Choice choice) {
    if (!loaded_ || busy_ || current_ < 0 || !merge_.chunks.at(current_).changed()) {
        return;
    }
    const MergeChunk& chunk = merge_.chunks.at(current_);
    if (choice == Choice::Ignore) {
        chunks_[current_].resolved = true;
        refreshView();
        return;
    }
    const QStringList lines = choice == Choice::Left ? chunk.yours
        : choice == Choice::Right                    ? chunk.theirs
                                                     : chunk.yours + chunk.theirs;
    const int index = current_;
    edit([this, index, &lines] { replaceChunk(index, lines); });
}

void MergeDialog::applyNonConflicting() {
    if (!loaded_ || busy_) {
        return;
    }
    edit([this] {
        for (int i = 0; i < chunks_.size(); ++i) {
            const MergeChunk& chunk = merge_.chunks.at(i);
            if (chunk.changed() && chunk.kind != Kind::Conflict && !chunks_.at(i).resolved) {
                replaceChunk(i, chunk.merged());
            }
        }
    });
}

void MergeDialog::refreshView() {
    highlight();
    const bool ready = loaded_ && !busy_;
    const bool onChange = ready && current_ >= 0 && merge_.chunks.at(current_).changed();
    acceptLeft_->setEnabled(onChange);
    acceptRight_->setEnabled(onChange);
    acceptBoth_->setEnabled(onChange && merge_.chunks.at(current_).kind == Kind::Conflict);
    ignore_->setEnabled(onChange && !chunks_.at(current_).resolved);
    const bool targets = !navigable().isEmpty();
    previous_->setEnabled(ready && targets);
    next_->setEnabled(ready && targets);
    bool pending = false;
    for (int i = 0; i < chunks_.size(); ++i) {
        pending = pending || (!chunks_.at(i).resolved && merge_.chunks.at(i).kind != Kind::Conflict);
    }
    nonConflicting_->setEnabled(ready && pending);
    apply_->setEnabled(ready);
    wholeYours_->setEnabled(!busy_);
    wholeTheirs_->setEnabled(!busy_);
    if (!loaded_) {
        return;
    }
    QStringList parts;
    if (merge_.coarse) {
        parts.append(tr("Large change grouped into one block"));
    }
    if (onChange && merge_.chunks.at(current_).kind == Kind::Conflict) {
        const QList<int> conflicts = navigable();
        parts.append(tr("Conflict %1 of %2").arg(conflicts.indexOf(current_) + 1).arg(conflicts.size()));
    }
    const int unresolved = unresolvedCount();
    parts.append(unresolved == 0 ? tr("All changes are resolved") : tr("%n unresolved change(s)", nullptr, unresolved));
    status_->setText(parts.join(QStringLiteral(" · ")));
}

void MergeDialog::highlight() {
    QList<QTextEdit::ExtraSelection> left;
    QList<QTextEdit::ExtraSelection> middle;
    QList<QTextEdit::ExtraSelection> right;
    for (int i = 0; i < chunks_.size() && i < merge_.chunks.size(); ++i) {
        const MergeChunk& chunk = merge_.chunks.at(i);
        if (!chunk.changed()) {
            continue;
        }
        const Chunk& place = chunks_.at(i);
        const int alpha = i == current_ ? kCurrentAlpha : place.resolved ? kResolvedAlpha : kHighlightAlpha;
        if (chunk.kind != Kind::Theirs) {
            addLines(left, left_, chunk.yoursStart, chunk.yours.size(), colourFor(chunk, chunk.yours), alpha);
        }
        if (chunk.kind != Kind::Yours) {
            addLines(right, right_, chunk.theirsStart, chunk.theirs.size(), colourFor(chunk, chunk.theirs), alpha);
        }
        const QColor colour = place.resolved ? currentTheme().mutedForeground : colourFor(chunk, chunk.merged());
        addLines(middle, result_, place.start, place.count, colour, alpha);
    }
    left_->setExtraSelections(left);
    result_->setExtraSelections(middle);
    right_->setExtraSelections(right);
}

void MergeDialog::apply() {
    if (!loaded_ || busy_) {
        return;
    }
    const QString text = resultText();
    const int unresolved = unresolvedCount();
    const bool markers = parseConflictMarkers(text).conflicts() > 0;
    if (unresolved > 0 || markers) {
        const QString question = markers ? tr("The result still contains conflict markers. Save it and mark the file as resolved?")
            : tr("%n change(s) are not resolved. Save the result and mark the file as resolved?", nullptr, unresolved);
        if (QMessageBox::question(this, tr("Apply"), question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
    }
    write(text);
}

void MergeDialog::write(const QString& text) {
    // 先存檔，否則存檔中的編輯器可能在之後蓋掉合併結果 / Save first, or an editor still saving could overwrite the result.
    if (!repository_->prepareWrite(this, saveAll_, [guard = QPointer(this), text] {
            if (guard) {
                guard->write(text);
            }
        })) {
        return;
    }
    busy_ = true;
    refreshView();
    auto error = std::make_shared<QString>();
    const QString title = tr("Resolve Conflicts");
    repository_->runTask(GitRepository::Lane::Write, repository_,
                         [path = path_, text, crlf = crlf_, error](const GitContext& ctx) {
                             *error = writeMergeResult(ctx, path, text, crlf);
                         },
                         [repository = repository_, guard = QPointer(this), title, error] {
                             emit repository->commandFinished(error->isEmpty(), title, *error);
                             repository->scheduleRefresh();
                             if (guard) {
                                 guard->finishWrite(*error);
                             }
                         });
}

void MergeDialog::resolveWhole(ConflictSide side) {
    if (busy_) {
        return;
    }
    busy_ = resolveConflictFiles(repository_, this, saveAll_, {path_}, side,
                                 [this](const QString& error) { finishWrite(error); });
    refreshView();
}

void MergeDialog::finishWrite(const QString& error) {
    busy_ = false;
    if (error.isEmpty()) {
        QDialog::accept();
        return;
    }
    refreshView();
    status_->setText(error);
}

void MergeDialog::reject() {
    if (busy_) {
        return;
    }
    if (loaded_ && result_->document()->isModified() &&
        QMessageBox::question(this, tr("Cancel"), tr("Discard the merge result?"), QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    QDialog::reject();
}

}  // namespace je
