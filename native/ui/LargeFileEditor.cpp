#include "ui/LargeFileEditor.h"

#include "core/BackgroundTasks.h"
#include "core/EditorConfig.h"
#include "core/FileSave.h"
#include "core/LanguageServers.h"
#include "core/WorkerPools.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/UiMetrics.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollBar>
#include <QSpinBox>
#include <QTextCursor>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

// 在 GUI 執行緒扣還額度。背景讀取的預估值只對送出當下有效，收到結果後須再檢查一次。
// Charge and release on the GUI thread. A worker's budget may be out of date when its result arrives.
qint64 allocated = 0;

struct ReadResult {
    LargeFileImage image;
    EditorConfigRules rules;
};

// 永不解構，QApplication 結束時清空並短暫等待（見 core/WorkerPools）
// Never destroyed; drained briefly when QApplication ends (see core/WorkerPools).
QThreadPool* fileReaders() {
    static QThreadPool* const pool = createWorkerPool(2);
    return pool;
}

constexpr int kSliceMs = 4;
constexpr int kCharactersPerEdit = 8192;
constexpr int kLinesPerEdit = 384;
// 以 16 像素行高設計的面板邊距 / Panel margins designed at a 16-pixel line height.
constexpr int kPanelDesignMarginX = 6;
constexpr int kPanelDesignMarginY = 2;

int sliceLength(QStringView text) {
    const int limit = static_cast<int>(std::min<qsizetype>(text.size(), kCharactersPerEdit));
    int lines = 0;
    for (int i = 0; i < limit; ++i) {
        if (text[i] == u'\n' && ++lines == kLinesPerEdit) {
            return i + 1;
        }
    }
    return limit > 1 && text[limit - 1].isHighSurrogate() ? limit - 1 : limit;
}

}  // namespace

LargeFileEditor::LargeFileEditor(CodeEditor* editor)
    : QObject(editor), editor_(editor), label_(new QLabel(editor)), page_(new QSpinBox(editor)), retry_(new QToolButton(editor)) {
    auto* panel = new QWidget(editor_);
    auto* layout = new QHBoxLayout(panel);
    layout->setContentsMargins(scaled(kPanelDesignMarginX), scaled(kPanelDesignMarginY), scaled(kPanelDesignMarginX),
                               scaled(kPanelDesignMarginY));
    label_->setTextFormat(Qt::PlainText);
    layout->addWidget(label_, 1);
    layout->addWidget(page_);
    layout->addWidget(retry_);
    page_->setAccessibleName(tr("Page"));
    page_->setKeyboardTracking(false);
    retry_->setObjectName(QStringLiteral("largeFileRetry"));
    editor_->setBottomPanel(panel);
    connect(page_, &QSpinBox::valueChanged, this, [this](int page) {
        if (state_ == State::Paged) {
            startRead(Request::Page, image_.encoding, page - 1);
        }
    });
    connect(retry_, &QToolButton::clicked, this, [this] { reload({}, nullptr); });
}

LargeFileEditor::~LargeFileEditor() {
    allocated -= reserved_;
    if (cancel_) {
        cancel_->store(true);
    }
}

bool LargeFileEditor::loading() const {
    return state_ == State::Reading || state_ == State::Applying;
}

bool LargeFileEditor::saving() const {
    return state_ == State::Saving || (state_ == State::Applying && request_ == Request::Save);
}

bool LargeFileEditor::editable() const {
    return state_ == State::Ready;
}

void LargeFileEditor::setReadOnly(bool on) {
    editor_->setReadOnly(on);
    for (auto* view : editor_->secondaryViews()) {
        view->setReadOnly(on);
    }
}

void LargeFileEditor::adopt(FileRevision previous) {
    reserved_ = documentCost(editor_->currentText().size(), editor_->blockCount(), previous.size);
    allocated += reserved_;
    image_.revision = std::move(previous);
    state_ = State::Ready;
    plainText_ = editor_->currentText().size() > kLanguageFeatureChars;
    updatePanel();
}

void LargeFileEditor::restore(const QString& text) {
    captureCarets();
    startRead(Request::Restore, {}, 0, text);
}

void LargeFileEditor::open() {
    if (cancel_) {
        cancel_->store(true);
    }
    startRead(Request::Open, {}, 0);
}

bool LargeFileEditor::reload(const QString& encoding, QString* error) {
    if (loading() || saving()) {
        if (error) {
            *error = tr("Wait for the current file operation to finish.");
        }
        return false;
    }
    QString codec = editor_->encodingChosen_ ? editor_->encodingName_ : editor_->editorConfig_.encoding;
    selectEncoding_ = !encoding.isEmpty();
    if (selectEncoding_) {
        codec = encoding;
    }
    if (state_ == State::Ready || paged()) {
        captureCarets();
    }
    startRead(state_ == State::Ready ? Request::Reload : Request::Open, codec, image_.page);
    return true;
}

void LargeFileEditor::captureCarets() {
    for (CodeEditor* view : QList<CodeEditor*>{editor_} + editor_->secondaryViews()) {
        const auto position = view->lspPosition(view->textCursor().position());
        carets_.append({view, position, paged() ? -1 : view->verticalScrollBar()->value()});
    }
}

void LargeFileEditor::save(const QString& destination) {
    const QString source = editor_->filePath();
    FileSave request;
    request.path = QFileInfo(destination).absoluteFilePath();
    request.text = editor_->currentText();
    request.encoding = editor_->encodingName_;
    request.separator = editor_->lineEnding_;
    request.lines = editor_->savedLineHashes_;
    request.caretLine = editor_->textCursor().blockNumber();
    if (editor_->cleanUpOnSave_) {
        request.cleanup = saveCleanup(editor_->languageId_, editor_->editorConfig_);
    }
    const QFileInfo target(request.path);
    if (request.path == source) {
        request.expected = image_.revision;
    } else if (target.exists()) {
        request.expected = {target.size(), target.lastModified(), {}};
    }
    revision_ = editor_->textRevision();
    state_ = State::Saving;
    updatePanel();
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    cancel_ = cancel;
    auto* watcher = new QFutureWatcher<LargeFileImage>(this);
    BackgroundTasks::instance().watch(watcher, tr("Saving %1…").arg(editor_->displayName()), [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, source, path = request.path] {
        watcher->deleteLater();
        cancel_.reset();
        finishSave(source, path, watcher->future().takeResult());
    });
    watcher->setFuture(QtConcurrent::run([request = std::move(request), cancel] {
        return writeFileSnapshot(request, *cancel);
    }));
}

void LargeFileEditor::finishSave(const QString& source, const QString& destination, LargeFileImage image) {
    state_ = State::Ready;
    updatePanel();
    if (editor_->filePath() != source || !image.error.isEmpty()) {
        const auto error = image.error.isEmpty() ? tr("The file was renamed while saving.") : image.error;
        showError(error);
        emit editor_->fileError(error);
        emit editor_->saveFinished(false);
        return;
    }
    const bool unchanged = revision_ == editor_->textRevision() && image.encoding == editor_->encodingName_
                           && image.separator == editor_->lineEnding_;
    if (source != destination) {
        editor_->filePath_ = destination;
        editor_->languageId_ = languageIdForPath(destination);
        editor_->setupSyntax();
    }
    if (!plainText_ && editor_->currentText().size() > kLanguageFeatureChars) {
        enterPlainText();
    }
    allocated += image.editCost - reserved_;
    reserved_ = image.editCost;
    if (unchanged && !image.change.empty()) {
        captureCarets();
        setReadOnly(true);
        applyImage(Request::Save, std::move(image));
        return;
    }
    // 儲存期間仍能打字。只將實際寫入磁碟的那一版標為已儲存。
    // Typing can continue while saving. Mark only the committed revision as clean.
    image_.revision = image.revision;
    editor_->diskSize_ = image.revision.size;
    editor_->diskModified_ = image.revision.modified;
    editor_->savedLineHashes_ = std::move(image.lineHashes);
    editor_->document()->setModified(!unchanged);
    editor_->syncViews();
    emit editor_->diskSnapshot(destination, image.diskBytes);
    editor_->reportOwnChanges(image.replaced, image.diskBytes);
    emit editor_->saved(destination);
    emit editor_->saveFinished(true);
}

void LargeFileEditor::startRead(Request request, const QString& encoding, int page, const QString& history) {
    readFallback_ = (state_ == State::Ready || state_ == State::Paged) ? state_ : State::Failed;
    state_ = State::Reading;
    setReadOnly(true);
    updatePanel();
    revision_ = editor_->textRevision();
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    cancel_ = cancel;
    const QString path = editor_->filePath();
    auto* watcher = new QFutureWatcher<ReadResult>(this);
    const auto label = request == Request::Restore ? tr("Updating %1…") : tr("Loading %1…");
    BackgroundTasks::instance().watch(watcher, label.arg(editor_->displayName()), [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel, request, path] {
        watcher->deleteLater();
        if (cancel_ != cancel) {
            return;
        }
        if (cancel->load()) {
            fail(tr("Loading cancelled."));
            return;
        }
        if (path != editor_->filePath() || revision_ != editor_->textRevision()) {
            fail(tr("The document changed while loading. Reload it to try again."));
            return;
        }
        auto result = watcher->future().takeResult();
        if (result.image.error.isEmpty() && !result.rules.isEmpty()) {
            editor_->applyEditorConfig(result.rules);
        }
        applyImage(request, std::move(result.image));
    });
    const qint64 available = request == Request::Page ? 0 : kLargeDocumentBudget - allocated + reserved_;
    const QString previous = request == Request::Reload || request == Request::Restore ? editor_->currentText() : QString();
    watcher->setFuture(QtConcurrent::run(fileReaders(), [path, encoding, page, cancel, available, request, previous, history] {
        if (request == Request::Restore) {
            return ReadResult{prepareHistoryRestore(history, previous, available), {}};
        }
        // 初次解碼前先在同個工作讀取規則。手動轉碼和翻頁保留已選擇的編碼。
        // Resolve rules before decoding once. Keep the selected encoding on manual reload and paging.
        auto rules = request == Request::Open ? readEditorConfig(path, cancel.get()) : EditorConfigRules{};
        auto image = readLargeFile(path, encoding.isEmpty() ? rules.encoding : encoding, page, *cancel, available);
        if (request == Request::Reload && image.error.isEmpty() && !image.paged() && !cancel->load()) {
            image.change = replacementRange(previous, image.text);
        }
        return ReadResult{std::move(image), std::move(rules)};
    }));
}

void LargeFileEditor::applyImage(Request request, LargeFileImage image) {
    if (!image.error.isEmpty()) {
        fail(image.error);
        return;
    }
    request_ = request;
    keepUndo_ = request == Request::Reload || request == Request::Save || request == Request::Restore;
    if (keepUndo_ && image.paged()) {
        fail(image.limitedByBudget ? tr("Close another large file before reloading this document.")
                                   : tr("This file now needs a paged view. Close and reopen it to switch views."));
        return;
    }
    if (request != Request::Save) {
        if (image.editCost > kLargeDocumentBudget - allocated + reserved_) {
            if (keepUndo_) {
                fail(tr("Close another large file before reloading this document."));
            } else {
                startRead(Request::Page, image.encoding, image.page);
            }
            return;
        }
        allocated += image.editCost - reserved_;
        reserved_ = image.editCost;
    }
    if (request == Request::Restore) {
        // 還原是未儲存的編輯。下次寫入前仍須核對原本的磁碟版本。
        // Restoring is an unsaved edit. A later save still needs the original disk fingerprint.
        image.revision = image_.revision;
        image.encoding = editor_->encodingName_;
    }
    image_ = std::move(image);
    state_ = State::Applying;
    offset_ = 0;
    end_ = static_cast<int>(image_.text.size());
    firstEdit_ = true;
    if (keepUndo_) {
        offset_ = image_.change.start;
        end_ = image_.change.end;
        remove_ = image_.change.remove;
    } else {
        const QSignalBlocker blocker(editor_->mirror());
        editor_->setUndoRedoEnabled(false);
        editor_->clear();
        remove_ = 0;
    }
    revision_ = editor_->textRevision();
    if (keepUndo_ && !plainText_) {
        replaceAtOnce();
    } else {
        insertSlice();
    }
}

// 有語言功能的文件照一般編輯換掉變動的那一段：語法樹、語言伺服器、書籤與中斷點都要知道這次變更，分段會讓它們看到半套內容
// A document with language features gets the changed range as one ordinary edit: the syntax tree, language server, bookmarks
// and breakpoints must all hear about it, and slices would show them half of the new content.
void LargeFileEditor::replaceAtOnce() {
    if (image_.text.size() > kLanguageFeatureChars) {
        enterPlainText();
        insertSlice();
        return;
    }
    QTextCursor cursor(editor_->document());
    cursor.setPosition(static_cast<int>(offset_));
    cursor.setPosition(static_cast<int>(offset_) + remove_, QTextCursor::KeepAnchor);
    cursor.insertText(image_.text.mid(offset_, end_ - offset_));
    revision_ = editor_->textRevision();
    finishRead();
}

void LargeFileEditor::enterPlainText() {
    plainText_ = true;
    editor_->leaveLanguageFeatures();
}

void LargeFileEditor::insertSlice() {
    if (state_ != State::Applying) {
        return;
    }
    if (revision_ != editor_->textRevision()) {
        fail(tr("The document changed while loading. Reload it to try again."));
        return;
    }
    QElapsedTimer timer;
    timer.start();
    // 分段插入不代表使用者編輯，否則書籤和中斷點會跟著每一段移動。
    // Insertion batches are not user edits. Sending them to observers would move bookmarks and breakpoints.
    QSignalBlocker blocker(editor_->mirror());
    while (remove_ > 0 || offset_ < end_) {
        QTextCursor cursor(editor_->document());
        cursor.setPosition(static_cast<int>(offset_));
        if (keepUndo_) {
            firstEdit_ ? cursor.beginEditBlock() : cursor.joinPreviousEditBlock();
        }
        if (remove_ > 0) {
            const int count = sliceLength(QStringView(editor_->currentText()).mid(offset_, remove_));
            cursor.setPosition(static_cast<int>(offset_) + count, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            remove_ -= count;
        } else {
            const int count = sliceLength(QStringView(image_.text).mid(offset_, end_ - offset_));
            cursor.insertText(image_.text.mid(offset_, count));
            offset_ += count;
        }
        if (keepUndo_) {
            cursor.endEditBlock();
        } else {
            editor_->document()->setModified(false);
        }
        firstEdit_ = false;
        revision_ = editor_->textRevision();
        if (timer.elapsed() >= kSliceMs) {
            label_->setText(tr("Loading %1%").arg(offset_ * 100 / std::max(1, end_)));
            QTimer::singleShot(0, this, &LargeFileEditor::insertSlice);
            return;
        }
    }
    blocker.unblock();
    finishRead();
}

void LargeFileEditor::finishRead() {
    cancel_.reset();
    state_ = image_.paged() ? State::Paged : State::Ready;
    if (request_ == Request::Restore) {
        image_.text.clear();
        setReadOnly(false);
        updatePanel();
        restoreCarets();
        emit editor_->fileLoaded();
        return;
    }
    editor_->diskSize_ = image_.revision.size;
    editor_->diskModified_ = image_.revision.modified;
    editor_->savedLineHashes_ = std::move(image_.lineHashes);
    editor_->encodingName_ = image_.encoding;
    editor_->encodingChosen_ |= selectEncoding_;
    selectEncoding_ = false;
    if (request_ != Request::Save) {
        const auto& configured = editor_->editorConfig_.lineSeparator;
        editor_->lineEnding_ = configured.isEmpty() ? image_.separator : configured;
    }
    image_.text.clear();
    if (editable()) {
        emit editor_->diskSnapshot(editor_->filePath(), image_.diskBytes);
        if (request_ == Request::Save) {
            editor_->reportOwnChanges(image_.replaced, image_.diskBytes);
        } else {
            editor_->forgetOthersChanges();
        }
        image_.diskBytes.clear();
        image_.replaced.reset();
    }
    editor_->setUndoRedoEnabled(editable());
    editor_->document()->setModified(false);
    setReadOnly(!editable());
    if (request_ == Request::Open) {
        plainText_ = !editable() || editor_->currentText().size() > kLanguageFeatureChars;
        editor_->setupSyntax();
    }
    editor_->syncViews();
    updatePanel();
    restoreCarets();
    if (request_ == Request::Save) {
        emit editor_->saved(editor_->filePath());
        emit editor_->saveFinished(true);
    } else if (!loading() && editor_->changedOnDisk()) {
        reload({}, nullptr);
    } else if (!loading()) {
        emit editor_->formatChanged();
        emit editor_->fileLoaded();
    }
}

void LargeFileEditor::fail(const QString& error) {
    const bool failedSave = saving();
    cancel_.reset();
    carets_.clear();
    state_ = state_ == State::Reading ? readFallback_ : State::Failed;
    setReadOnly(!editable());
    updatePanel();
    showError(error);
    emit editor_->fileError(error);
    if (failedSave) {
        emit editor_->saveFinished(false);
    }
}

void LargeFileEditor::showError(const QString& error) {
    label_->setText(error);
    label_->setToolTip(error);
    label_->parentWidget()->show();
    editor_->refreshViewportMargins();
}

void LargeFileEditor::updatePanel() {
    // 有語言功能的文件和一般檔案看起來一樣，存檔與重新載入時也不讓版面跳動 / A document with language features looks like any
    // other file, and saving or reloading does not make the layout jump.
    label_->parentWidget()->setVisible(plainText_ || state_ == State::Failed);
    page_->setVisible(state_ == State::Paged);
    retry_->setVisible(state_ == State::Failed || (paged() && image_.limitedByBudget));
    retry_->setText(paged() ? tr("Try editing") : tr("Reload"));
    retry_->setToolTip(paged() ? tr("Close another large file to free memory, then try editing here.") : tr("Reload"));
    if (state_ == State::Paged) {
        const QSignalBlocker blocker(page_);
        page_->setRange(1, static_cast<int>(image_.pageStarts.size()));
        page_->setValue(image_.page + 1);
        page_->setPrefix(tr("Page") + u' ');
        page_->setSuffix(QStringLiteral(" / %1").arg(image_.pageStarts.size()));
        const auto start = image_.pageStarts.at(image_.page);
        label_->setText(image_.limitedByBudget
                            ? tr("Read-only to save memory • Line %1, column %2").arg(start.line + 1).arg(start.character + 1)
                            : tr("Read-only page from line %1, column %2").arg(start.line + 1).arg(start.character + 1));
    } else if (state_ == State::Ready) {
        label_->setText(tr("Large file • Plain text editing"));
    } else {
        label_->setText(saving() ? tr("Saving…") : tr("Loading…"));
    }
    label_->setToolTip(label_->text());
    editor_->refreshViewportMargins();
}

LspPosition LargeFileEditor::sourcePosition(LspPosition local) const {
    if (paged()) {
        const auto start = image_.pageStarts.at(image_.page);
        if (local.line == 0) {
            local.character += start.character;
        }
        local.line += start.line;
    }
    return local;
}

bool LargeFileEditor::deferNavigation(CodeEditor* view, LspPosition& position) {
    if (!loading() && !image_.paged()) {
        return false;
    }
    if (loading() || image_.pageFor(position) != image_.page) {
        carets_.removeIf([view](const Caret& caret) { return !caret.view || caret.view == view; });
        carets_.append({view, position});
        if (!loading()) {
            startRead(Request::Page, image_.encoding, image_.pageFor(position));
        }
        return true;
    }
    const auto start = image_.pageStarts.at(image_.page);
    position.line -= start.line;
    if (position.line == 0) {
        position.character -= start.character;
    }
    return false;
}

void LargeFileEditor::restoreCarets() {
    if (image_.paged() && !carets_.isEmpty()) {
        const int page = image_.pageFor(carets_.last().position);
        if (page != image_.page) {
            startRead(Request::Page, image_.encoding, page);
            return;
        }
    }
    for (CodeEditor* view : QList<CodeEditor*>{editor_} + editor_->secondaryViews()) {
        QTextCursor cursor(view->document());
        view->setTextCursor(cursor);
        view->verticalScrollBar()->setValue(0);
    }
    for (const Caret& caret : std::as_const(carets_)) {
        if (!caret.view || (image_.paged() && image_.pageFor(caret.position) != image_.page)) {
            continue;
        }
        LspPosition local = caret.position;
        deferNavigation(caret.view, local);
        QTextCursor cursor(caret.view->document());
        cursor.setPosition(caret.view->positionAt(local));
        caret.view->setTextCursor(cursor);
        if (caret.scroll >= 0) {
            caret.view->verticalScrollBar()->setValue(caret.scroll);
        } else {
            caret.view->centerCursor();
        }
    }
    carets_.clear();
}

}  // namespace je
