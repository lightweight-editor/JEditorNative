#include "ui/CodeEditor.h"

#include "core/BreakpointStore.h"
#include "core/Emmet.h"
#include "core/FileSave.h"
#include "core/IntegrationDraft.h"
#include "core/LanguageRegistry.h"
#include "core/LanguageServers.h"
#include "core/ProjectLifecycle.h"
#include "core/Settings.h"
#include "core/TextEncodings.h"
#include "core/TextIndent.h"
#include "syntax/DocumentMirror.h"
#include "syntax/SyntaxTree.h"
#include "syntax/RuleHighlighter.h"
#include "syntax/TreeSitterHighlighter.h"
#include "ui/CodeVisionLayout.h"
#include "ui/FoldingController.h"
#include "ui/LargeFileEditor.h"
#include "ui/MultiCursor.h"
#include "ui/Theme.h"

#include <QAbstractItemView>
#include <QCompleter>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollBar>
#include <QStringDecoder>
#include <QStringEncoder>
#include <QTextBlock>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>

namespace je {

namespace {

constexpr int kBracketScanLimit = 50000;
constexpr int kLineNumberPadding = 12;
constexpr int kMinimumDigits = 3;
// 中斷點圓點放在行號左邊的留白裡，直徑與邊距以像素計
// The breakpoint dot sits in the padding left of the line numbers; diameter and margin in pixels.
constexpr int kBreakpointDiameter = 10;
constexpr int kBreakpointMargin = 1;
// Git 變更標記：寬度與位置都落在行號右邊的留白裡，行號區不必變寬
// Git change markers sit in the padding right of the numbers, so the gutter does not widen.
constexpr int kChangeBarWidth = 3;
constexpr int kChangeBarMargin = 2;
constexpr int kDeletionMarkSize = 4;
constexpr std::uint8_t kNoMark = 0;
constexpr std::uint8_t kAddedMark = 1;
constexpr std::uint8_t kModifiedMark = 2;
constexpr QStringView kOpening = u"([{";
constexpr QStringView kClosing = u")]}";
// 上面的像素值以 16 像素行高設計；行號區跟著編輯器字型（含縮放）放大，大字型時圓點與標記不會顯得過小。
// The pixel values above are designed for a 16-pixel line; the gutter grows with the editor font, zoom
// included, so dots and markers do not look tiny at large sizes.
constexpr double kDesignLineHeight = 16.0;

// 只放大不縮小：小字型時維持原本的行號區 / Only enlarge, so small fonts keep the original gutter.
int gutterPixels(const QWidget* editor, int designPixels) {
    return std::max(designPixels, qRound(designPixels * editor->fontMetrics().height() / kDesignLineHeight));
}

// 摺疊標記那一欄和行號區其他部分一樣跟著字型與縮放變寬，大字型時三角形才點得到
// The fold-marker column widens with the font and zoom like the rest of the gutter, so the triangle stays
// easy to hit at large sizes.
int foldColumnWidth(const QWidget* editor) {
    return gutterPixels(editor, FoldingController::kMarkerDesignWidth);
}

// 主視窗動作佔用的快捷鍵：文字元件不能先把它們吃掉（例如 Qt 內建 Ctrl+Y 是重做）
// Shortcuts taken by the main window's actions; the text widget must not swallow them first (Qt
// binds Ctrl+Y to Redo, for one).
QList<QKeySequence>& reservedShortcuts() {
    static QList<QKeySequence> shortcuts;
    return shortcuts;
}

class LineNumberArea : public QWidget {
public:
    explicit LineNumberArea(CodeEditor* editor) : QWidget(editor), editor_(editor) {}
    QSize sizeHint() const override { return {editor_->lineNumberAreaWidth(), 0}; }

protected:
    void paintEvent(QPaintEvent* event) override { editor_->paintLineNumbers(event); }
    void mousePressEvent(QMouseEvent* event) override { editor_->lineNumberAreaPressed(event); }
    void mouseReleaseEvent(QMouseEvent* event) override {
        // 外層沒有收到行號欄的左鍵按下事件，也不該收到單獨的放開事件。
        // Gutter clicks consume the left press. Keep its release from reaching an ancestor on its own.
        if (event->button() == Qt::LeftButton) {
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }
    void contextMenuEvent(QContextMenuEvent* event) override { editor_->lineNumberAreaMenu(event); }

private:
    CodeEditor* editor_;
};

bool isIdentifierChar(QChar ch) {
    return ch.isLetterOrNumber() || ch == u'_';
}

// 選取範圍涵蓋的第一個與最後一個區塊 / The first and last blocks a selection covers.
std::pair<QTextBlock, QTextBlock> selectedBlocks(const QTextCursor& cursor) {
    QTextDocument* document = cursor.document();
    const int start = cursor.selectionStart();
    int end = cursor.selectionEnd();
    // 選取結束在行首時，那一行不算在內 / A selection ending at a line start leaves that line out.
    if (cursor.hasSelection() && end > start && document->findBlock(end).position() == end) {
        --end;
    }
    return {document->findBlock(start), document->findBlock(end)};
}

QTextEdit::ExtraSelection underline(QTextDocument* document, int start, int end, const QColor& color) {
    QTextEdit::ExtraSelection selection;
    selection.cursor = QTextCursor(document);
    selection.cursor.setPosition(start);
    selection.cursor.setPosition(end, QTextCursor::KeepAnchor);
    selection.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    selection.format.setUnderlineColor(color);
    return selection;
}

}  // namespace

CodeEditor::CodeEditor(QWidget* parent)
    : QPlainTextEdit(parent), lineNumberArea_(new LineNumberArea(this)), mirror_(new DocumentMirror(document(), this)) {
    document()->setDocumentLayout(new CodeVisionLayout(document()));
    initialize();
}

CodeEditor::CodeEditor(CodeEditor* primary, QWidget* parent)
    : QPlainTextEdit(parent), lineNumberArea_(new LineNumberArea(this)), mirror_(primary->mirror_), primary_(primary) {
    // 共用同一份文件：上色格式存在文件的區塊裡，所以第二個檢視不必自己上色
    // Share the document: colouring lives in its blocks, so the second view needs no highlighter.
    setDocument(primary->document());
    primary->views_.append(this);
    primary->syncViews();
    initialize();
}

void CodeEditor::initialize() {
    setFont(editorFont());
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(fontMetrics().horizontalAdvance(u' ') * indentWidth_);
    // blame 註記對應的是編輯前的文字，一改就過時 / Blame annotations describe the text before an edit; any edit outdates them.
    connect(mirror_, &DocumentMirror::changed, this, [this] {
        if (!annotations_.isEmpty()) {
            setAnnotations({});
        }
    });
    setFrameShape(QFrame::NoFrame);
    // 摺疊是區塊的可見性，屬於文件：分割檢視沿用主要編輯器的摺疊
    // Folding is block visibility, which belongs to the document: a split view uses the primary's folds.
    folding_ = primary_ != nullptr ? primary_->folding_ : new FoldingController(this);
    multiCursor_ = new MultiCursor(this);
    applyTheme();
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &CodeEditor::applyTheme);
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, &CodeEditor::applyEditorFont);
    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeEditor::updateLineNumberAreaWidth);
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditor::updateLineNumberArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        updateBracketMatch();
        refreshExtraSelections();
        const QTextCursor cursor = textCursor();
        const auto position = lspPosition(cursor.position());
        emit cursorMoved(position.line, position.character);
    });
    updateLineNumberAreaWidth();
    refreshExtraSelections();
}

CodeEditor::~CodeEditor() {
    // 分割檢視借用這裡的文件與鏡像，必須先刪 / Split views borrow this document and mirror, so they go first.
    const QList<QPointer<CodeEditor>> views = views_;
    for (const QPointer<CodeEditor>& view : views) {
        delete view.data();
    }
}

QList<CodeEditor*> CodeEditor::secondaryViews() const {
    QList<CodeEditor*> result;
    for (const QPointer<CodeEditor>& view : views_) {
        if (view != nullptr) {
            result.append(view);
        }
    }
    return result;
}

void CodeEditor::syncViews() {
    for (CodeEditor* view : secondaryViews()) {
        view->filePath_ = filePath_;
        if (largeFile_) {
            view->setReadOnly(isReadOnly());
        }
        view->languageId_ = languageId_;
        view->syntaxTree_ = syntaxTree_;
        view->lineEnding_ = lineEnding_;
        view->encodingName_ = encodingName_;
        view->lineNumberArea_->update();
    }
}

void CodeEditor::addViewportPainter(ViewportPainter painter, bool underText) {
    (underText ? underlays_ : overlays_).append(std::move(painter));
    viewport()->update();
}

void CodeEditor::setRunColumnWidth(int width) {
    if (width != runColumnWidth_) {
        runColumnWidth_ = width;
        refreshViewportMargins();
        lineNumberArea_->update();
    }
}

int CodeEditor::runColumnLeft() const {
    return lineNumberArea_->width() - gutterPixels(this, kLineNumberPadding) - foldColumnWidth(this) - runColumnWidth_;
}

void CodeEditor::setLineNumbersVisible(bool visible) {
    if (visible != lineNumbersVisible_) {
        lineNumbersVisible_ = visible;
        refreshViewportMargins();
        lineNumberArea_->update();
    }
}

void CodeEditor::setBottomPanel(QWidget* panel) {
    bottomPanel_ = panel;
    panel->setParent(this);
    refreshViewportMargins();
}

void CodeEditor::setRightPanel(QWidget* panel) {
    rightPanel_ = panel;
    if (panel != nullptr) {
        panel->setParent(this);
        panel->show();
    }
    refreshViewportMargins();
}

int CodeEditor::rightPanelWidth() const {
    return rightPanel_ != nullptr && !rightPanel_->isHidden() ? rightPanel_->sizeHint().width() : 0;
}

int CodeEditor::bottomPanelHeight() const {
    return bottomPanel_ != nullptr && !bottomPanel_->isHidden() ? bottomPanel_->sizeHint().height() : 0;
}

void CodeEditor::refreshViewportMargins() {
    updateLineNumberAreaWidth();
    const QRect area = contentsRect();
    const int bottom = bottomPanelHeight();
    lineNumberArea_->setGeometry(QRect(area.left(), area.top(), lineNumberAreaWidth(), area.height() - bottom));
    if (bottomPanel_ != nullptr) {
        // 緊貼在文字區底下、水平捲軸上面，寬度和行號區加文字區一樣
        // Right under the text area and above the horizontal scroll bar, as wide as gutter plus text.
        const QRect text = viewport()->geometry();
        bottomPanel_->setGeometry(QRect(area.left(), text.bottom() + 1, text.right() + 1 - area.left(), bottom));
    }
    if (rightPanel_ != nullptr) {
        const QRect text = viewport()->geometry();
        rightPanel_->setGeometry(QRect(text.right() + 1, text.top(), rightPanelWidth(), text.height()));
    }
}

void CodeEditor::setCompleter(QCompleter* completer) {
    completer_ = completer;
}

QString CodeEditor::displayName() const {
    return filePath_.isEmpty() ? tr("untitled") : QFileInfo(filePath_).fileName();
}

const QString& CodeEditor::currentText() const {
    return mirror_->text();
}

int CodeEditor::textRevision() const {
    return mirror_->revision();
}

LargeFileEditor* CodeEditor::largeFile() const {
    return primary_ ? primary_->largeFile_ : largeFile_;
}

bool CodeEditor::isLargeFile() const {
    return largeFile() != nullptr && largeFile()->plainText();
}

bool CodeEditor::isLoading() const {
    return largeFile() && largeFile()->loading();
}

bool CodeEditor::isSaving() const {
    return largeFile() && largeFile()->saving();
}

bool CodeEditor::isPaged() const {
    return largeFile() && largeFile()->paged();
}

CodeEditor::DiskRead CodeEditor::readDiskText(const QString& path, QString* text, QString* error) {
    QFile file(path);
    if (file.size() >= kBackgroundFileBytes) {
        return DiskRead::Background;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return DiskRead::Failed;
    }
    // 大小查詢和實際讀取之間，檔案可能已被別的程式換掉。
    // A different process can replace the file between the size check and the actual read.
    const QByteArray bytes = file.read(kBackgroundFileBytes);
    if (file.error() != QFile::NoError) {
        if (error) {
            *error = file.errorString();
        }
        return DiskRead::Failed;
    }
    if (bytes.size() >= kBackgroundFileBytes || !file.atEnd()) {
        return DiskRead::Background;
    }
    *text = decode(bytes);
    diskDigest_ = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    forgetOthersChanges();
    emit diskSnapshot(QFileInfo(path).absoluteFilePath(), bytes);
    return DiskRead::Loaded;
}

void CodeEditor::adoptLargeFile() {
    if (largeFile_) {
        return;
    }
    largeFile_ = new LargeFileEditor(this);
    largeFile_->adopt({diskSize_, diskModified_, diskDigest_});
    if (largeFile_->plainText()) {
        leaveLanguageFeatures();
    }
}

void CodeEditor::leaveLanguageFeatures() {
    setupSyntax();
    for (auto* view : secondaryViews()) {
        emit view->largeFileModeEntered();
    }
    emit largeFileModeEntered();
}

QString CodeEditor::decode(QByteArray bytes) {
    // 使用者選過編碼就一直用它（外部修改後重新載入也是）；否則依 BOM 與內容判斷
    // Once the user has chosen an encoding it sticks, reloads included; otherwise detect it from
    // the BOM and the content.
    if (!encodingChosen_) {
        encodingName_ = detectEncoding(bytes);
    }
    QString text = decodeText(bytes, encodingName_).value_or(QString::fromUtf8(bytes));
    lineEnding_ = text.contains(QStringLiteral("\r\n")) ? QStringLiteral("\r\n")
                  : text.contains(u'\r')                 ? QStringLiteral("\r")
                                                         : QStringLiteral("\n");
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    return text;
}

bool CodeEditor::reloadWithEncoding(const QString& name, QString* error) {
    if (primary_) {
        return primary_->reloadWithEncoding(name, error);
    }
    if (!largeFile_ && !filePath_.isEmpty() && QFileInfo(filePath_).size() >= kBackgroundFileBytes) {
        adoptLargeFile();
    }
    if (largeFile()) {
        return largeFile()->reload(name, error);
    }
    encodingChosen_ = true;
    encodingName_ = name;
    const bool ok = filePath_.isEmpty() || reloadFromDisk(error);
    emit formatChanged();
    return ok;
}

void CodeEditor::convertToEncoding(const QString& name) {
    if (isReadOnly()) {
        return;
    }
    if (name == encodingName_) {
        return;
    }
    encodingChosen_ = true;
    encodingName_ = name;
    // 下次存檔才寫成新編碼；標成已修改，使用者才知道要存 / Written on the next save; marked modified so the user knows.
    document()->setModified(true);
    emit formatChanged();
}

void CodeEditor::setLineSeparator(const QString& separator) {
    if (isReadOnly()) {
        return;
    }
    if (separator != lineEnding_) {
        lineEnding_ = separator;
        document()->setModified(true);
        emit formatChanged();
    }
}

void CodeEditor::setHighlightLayer(HighlightLayer layer, const QList<QTextEdit::ExtraSelection>& selections) {
    highlightLayers_[static_cast<int>(layer)] = selections;
    refreshExtraSelections();
}

void CodeEditor::addGutterPainter(GutterPainter painter) {
    gutterPainters_.append(std::move(painter));
}

void CodeEditor::rememberDiskState() {
    const QFileInfo info(filePath_);
    diskModified_ = info.lastModified();
    diskSize_ = info.size();
    savedLineHashes_ = lineHashes(mirror_->text());
}

void CodeEditor::cleanUpBeforeSave() {
    const SaveCleanup cleanup = saveCleanup(languageId_, editorConfig_);
    const QString& text = mirror_->text();
    const QString cleaned = cleanUpForSave(text, cleanup.spaces, savedLineHashes_, textCursor().blockNumber(),
                                           cleanup.finalNewline);
    if (cleaned == text) {
        return;
    }
    // 只刪掉每行尾端多出來的部分，游標與捲動都不動 / Only each line's surplus tail is removed, so caret and scroll stay.
    const QStringList newLines = cleaned.split(u'\n');
    QTextCursor edit(document());
    edit.beginEditBlock();
    for (QTextBlock block = document()->firstBlock(); block.isValid(); block = block.next()) {
        const int number = block.blockNumber();
        if (number < newLines.size() && newLines[number].size() < block.text().size()) {
            edit.setPosition(block.position() + static_cast<int>(newLines[number].size()));
            edit.setPosition(block.position() + block.length() - 1, QTextCursor::KeepAnchor);
            edit.removeSelectedText();
        }
    }
    if (cleaned.endsWith(u'\n') && !mirror_->text().endsWith(u'\n')) {
        edit.movePosition(QTextCursor::End);
        edit.insertText(QStringLiteral("\n"));
    }
    edit.endEditBlock();
}

bool CodeEditor::changedOnDisk() const {
    if (filePath_.isEmpty() || isLoading() || isSaving()) {
        return false;
    }
    const QFileInfo info(filePath_);
    return info.exists() && (info.lastModified() != diskModified_ || info.size() != diskSize_);
}

bool CodeEditor::reloadFromDisk(QString* error) {
    if (primary_) {
        return primary_->reloadFromDisk(error);
    }
    if (largeFile()) {
        return largeFile()->reload({}, error);
    }
    QString text;
    const auto state = readDiskText(filePath_, &text, error);
    if (state == DiskRead::Background) {
        adoptLargeFile();
        return largeFile_->reload({}, error);
    }
    if (state == DiskRead::Failed) {
        return false;
    }
    // 用一般的編輯換掉內容，Ctrl+Z 還能回到重新載入之前
    // Replace the content with an ordinary edit, so Ctrl+Z still goes back to before the reload.
    replaceAllText(text);
    document()->setModified(false);
    rememberDiskState();
    return true;
}

bool CodeEditor::loadFile(const QString& path, QString* error) {
    if (primary_) {
        return primary_->loadFile(path, error);
    }
    if (isSaving()) {
        if (error) {
            *error = tr("Wait for the current file operation to finish.");
        }
        return false;
    }
    const QFileInfo info(path);
    QString text;
    const auto state = readDiskText(path, &text, error);
    if (state == DiskRead::Failed) {
        return false;
    }
    if (largeFile_) {
        delete largeFile_;
        largeFile_ = nullptr;
        delete bottomPanel_.data();
        setReadOnly(false);
        setUndoRedoEnabled(true);
        refreshViewportMargins();
    }
    if (state == DiskRead::Background) {
        filePath_ = info.absoluteFilePath();
        languageId_ = languageIdForPath(filePath_);
        largeFile_ = new LargeFileEditor(this);
        setupSyntax();
        largeFile_->open();
        return true;
    }
    filePath_ = info.absoluteFilePath();
    languageId_ = languageIdForPath(filePath_);
    setPlainText(text);
    document()->setModified(false);
    rememberDiskState();
    setupSyntax();
    return true;
}

bool CodeEditor::save(QString* error) {
    return saveAs(filePath_, error);
}

bool CodeEditor::saveAs(const QString& path, QString* error) {
    // 分割檢視存檔就是存主要編輯器的文件 / Saving a split view saves the primary editor's document.
    if (primary_ != nullptr) {
        return primary_->saveAs(path, error);
    }
    if (largeFile_ && !largeFile_->editable()) {
        if (error) {
            *error = tr("This document is not available for saving.");
        }
        return false;
    }
    if (path.isEmpty()) {
        if (error != nullptr) {
            *error = tr("No file name");
        }
        return false;
    }
    if (!largeFile_ && mirror_->text().size() >= kBackgroundFileBytes) {
        adoptLargeFile();
    }
    if (largeFile_) {
        largeFile_->save(path);
        return true;
    }
    if (cleanUpOnSave_) {
        cleanUpBeforeSave();
    }
    QString text = mirror_->text();
    if (lineEnding_ != QStringLiteral("\n")) {
        text.replace(u'\n', lineEnding_);
    }
    const std::optional<QByteArray> encoded = encodeText(text, encodingName_);
    if (!encoded) {
        if (error != nullptr) {
            *error = tr("Some characters cannot be saved in %1; choose another encoding (File › Convert to Encoding)")
                         .arg(encodingName_);
        }
        return false;
    }
    const QByteArray& bytes = *encoded;
    const bool renamed = QFileInfo(path).absoluteFilePath() != filePath_;
    const std::optional<QByteArray> replaced = replacedContent(path, renamed ? QByteArray() : diskDigest_);
    // QSaveFile 先寫暫存檔再換上去，存到一半當掉也不會毀掉原檔
    // QSaveFile writes a temporary file and swaps it in, so a crash mid-save never ruins the original.
    if (const QString failure = writeFileReplacing(path, bytes); !failure.isEmpty()) {
        if (error != nullptr) {
            *error = failure;
        }
        return false;
    }
    filePath_ = QFileInfo(path).absoluteFilePath();
    if (renamed) {
        languageId_ = languageIdForPath(filePath_);
        setupSyntax();
    }
    document()->setModified(false);
    rememberDiskState();
    diskDigest_ = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    syncViews();
    emit diskSnapshot(filePath_, bytes);
    reportOwnChanges(replaced, bytes);
    emit saved(filePath_);
    return true;
}

void CodeEditor::beginOthersChange() {
    if (primary_ != nullptr) {
        primary_->beginOthersChange();
    } else if (!othersFrom_) {
        othersFrom_ = mirror_->text();
    }
}

void CodeEditor::endOthersChange() {
    if (primary_ != nullptr) {
        primary_->endOthersChange();
        return;
    }
    if (!othersFrom_) {
        return;
    }
    const QString before = *std::exchange(othersFrom_, std::nullopt);
    const QString after = mirror_->text();
    if (!othersChanges_.isEmpty() && othersChanges_.last().after == before) {
        othersChanges_.last().after = after;
    } else if (before != after) {
        othersChanges_.append({before, after});
    }
}

void CodeEditor::forgetOthersChanges() {
    othersChanges_.clear();
    othersFrom_.reset();
}

void CodeEditor::reportOwnChanges(const std::optional<QByteArray>& before, const QByteArray& after) {
    // 代理還沒改完就存檔：到這裡為止算它的，存完再接著算 / Saved before the agent was done: what is there so far is the agent's, and the
    // rest is counted from here.
    const bool unfinished = othersFrom_.has_value();
    endOthersChange();
    QList<SavedText> saves;
    if (before) {
        QByteArray from = *before;
        for (const OthersChange& change : std::as_const(othersChanges_)) {
            saves.append({from, change.before.toUtf8()});
            from = change.after.toUtf8();
        }
        saves.append({from, after});
    }
    forgetOthersChanges();
    if (unfinished) {
        beginOthersChange();
    }
    if (!saves.isEmpty()) {
        emit ownChangesSaved(filePath_, saves);
    }
}

void CodeEditor::setFilePath(const QString& path) {
    filePath_ = QFileInfo(path).absoluteFilePath();
    const QString language = languageIdForPath(filePath_);
    if (language != languageId_) {
        languageId_ = language;
        setupSyntax();
    }
    rememberDiskState();
    syncViews();
    emit pathChanged(filePath_);
}

void CodeEditor::setLanguage(const QString& languageId) {
    languageId_ = languageId;
    setupSyntax();
    emit languageChanged();
}

QString CodeEditor::indentUnit() const {
    return useTabs_ ? QStringLiteral("\t") : QString(indentWidth_, u' ');
}

void CodeEditor::applyEditorConfig(const EditorConfigRules& rules) {
    // EditorConfig（PyCharm 內建）：縮排、換行、編碼、存檔規則與右邊界，蓋過每種語言的設定
    // EditorConfig (bundled with PyCharm): indentation, line separator, encoding, save rules and the
    // right margin, over the per-language settings.
    editorConfig_ = rules;
    useTabs_ = rules.useTabs.value_or(false);
    if (rules.indentSize > 0) {
        setIndentWidth(rules.indentSize);
    }
    if (rules.tabWidth > 0) {
        setTabStopDistance(fontMetrics().horizontalAdvance(u' ') * rules.tabWidth);
    }
    const bool bothUtf8 = rules.encoding.startsWith(QStringLiteral("UTF-8")) && encodingName_.startsWith(QStringLiteral("UTF-8"));
    if (!isLoading() && !rules.encoding.isEmpty() && rules.encoding != encodingName_) {
        if (bothUtf8 || document()->isModified()) {
            encodingName_ = rules.encoding;
            emit formatChanged();
        } else {
            reloadWithEncoding(rules.encoding, nullptr);
        }
    }
    // 重新解碼會重新偵測磁碟上的換行，最後再套用專案的存檔設定。
    // Decoding redetects line endings on disk. Apply the project's save rule last.
    if (!rules.lineSeparator.isEmpty() && rules.lineSeparator != lineEnding_) {
        lineEnding_ = rules.lineSeparator;
        emit formatChanged();
    }
    setProperty("jeRightMargin", rules.maxLineLength > 0 ? QVariant(rules.maxLineLength) : QVariant());
    viewport()->update();
}

void CodeEditor::setIndentWidth(int width) {
    if (width <= 0) {
        return;
    }
    indentWidth_ = width;
    setTabStopDistance(fontMetrics().horizontalAdvance(u' ') * indentWidth_);
}

void CodeEditor::setupSyntax() {
    // 每種語言各自的縮排寬度（Settings › Editor）/ Each language's own indent width (Settings › Editor).
    setIndentWidth(editorConfig_.indentSize > 0 ? editorConfig_.indentSize : indentSize(languageId_));
    // 語法樹與上色屬於主要編輯器 / The syntax tree and colouring belong to the primary editor.
    if (primary_ != nullptr) {
        return;
    }
    delete highlighter_;
    highlighter_ = nullptr;
    delete syntaxTree_;
    syntaxTree_ = nullptr;
    if (isLargeFile()) {
        syncViews();
        return;
    }
    const TSLanguage* grammar = grammarFor(languageId_);
    const HighlightQuery* query = highlightQueryFor(languageId_);
    if (grammar != nullptr && query != nullptr) {
        syntaxTree_ = new SyntaxTree(mirror_, grammar, this);
        highlighter_ = new TreeSitterHighlighter(document(), syntaxTree_, query, currentTheme().tokens);
        connect(mirror_, &DocumentMirror::changed, highlighter_, &SemanticHighlighter::textChanged);
        folding_->scheduleUpdate();
        syncViews();
        return;
    }
    const auto* language = LanguageRegistry::instance().byId(languageId_);
    if (language && !language->treeSitter.isEmpty() && !filePath_.isEmpty()
        && languageIdForPath(filePath_) == languageId_) {
        const auto* plugin = PluginRegistry::instance().plugin(language->pluginId);
        if (plugin && !plugin->builtIn) {
            syntaxTree_ = new SyntaxTree(mirror_, nullptr, this);
            connect(syntaxTree_, &SyntaxTree::rangeInvalidated, this, [this] { folding_->scheduleUpdate(); });
        }
    }
    if (language && (syntaxTree_ || !language->highlight.isEmpty() || !language->textMate.file.isEmpty())) {
        highlighter_ = new RuleHighlighter(document(), mirror_, *language, currentTheme().tokens, syntaxTree_);
        connect(mirror_, &DocumentMirror::changed, highlighter_, &SemanticHighlighter::textChanged);
    }
    folding_->scheduleUpdate();
    syncViews();
}

int CodeEditor::positionAt(const LspPosition& position) const {
    const QTextBlock block = document()->findBlockByNumber(position.line);
    if (!block.isValid()) {
        return document()->characterCount() - 1;
    }
    return block.position() + std::clamp(position.character, 0, block.length() - 1);
}

LspPosition CodeEditor::lspPosition(int position) const {
    const QTextBlock block = document()->findBlock(position);
    LspPosition local{block.blockNumber(), position - block.position()};
    return isPaged() ? largeFile()->sourcePosition(local) : local;
}

void CodeEditor::goTo(const LspPosition& position) {
    LspPosition local = position;
    if (largeFile() && largeFile()->deferNavigation(this, local)) {
        return;
    }
    QTextCursor cursor = textCursor();
    cursor.setPosition(positionAt(local));
    setTextCursor(cursor);
    centerCursor();
    setFocus();
}

int CodeEditor::identifierStart(int position) const {
    const QString& text = mirror_->text();
    int start = std::min(position, static_cast<int>(text.size()));
    while (start > 0 && isIdentifierChar(text[start - 1])) {
        --start;
    }
    return start;
}

QString CodeEditor::wordAt(const QTextCursor& cursor) const {
    const QString& text = mirror_->text();
    const int position = cursor.position();
    const int start = identifierStart(position);
    int end = position;
    while (end < text.size() && isIdentifierChar(text[end])) {
        ++end;
    }
    return text.mid(start, end - start);
}

void CodeEditor::applyTextEdits(QList<LspTextEdit> edits) {
    if (largeFile() != nullptr && isReadOnly()) {
        return;
    }
    // 從後往前套用，前面的位置才不會被後面的編輯推移
    // Apply from the end backwards so earlier positions are not shifted by later edits.
    // 同一位置的插入要照陣列順序出現（LSP 規定），所以先反轉再穩定排序
    // Inserts at one position must appear in array order (per LSP), so reverse before the stable sort.
    std::reverse(edits.begin(), edits.end());
    std::stable_sort(edits.begin(), edits.end(), [](const LspTextEdit& left, const LspTextEdit& right) {
        if (left.range.start.line != right.range.start.line) {
            return left.range.start.line > right.range.start.line;
        }
        return left.range.start.character > right.range.start.character;
    });
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (const LspTextEdit& edit : edits) {
        cursor.setPosition(positionAt(edit.range.start));
        cursor.setPosition(positionAt(edit.range.end), QTextCursor::KeepAnchor);
        cursor.insertText(edit.newText);
    }
    cursor.endEditBlock();
}

bool CodeEditor::canAdopt(const AdoptionFile& file) const {
    if (!file.error.isEmpty() || isSecondaryView() || isReadOnly() || isLargeFile() || isLoading() || isSaving()
        || !isUndoRedoEnabled() || othersFrom_ || diskDigest_.isEmpty() || diskDigest_ != file.digests.back()
        || pathKey(filePath_) != pathKey(file.path) || encodingName_ != file.encoding || lineEnding_ != file.separator) {
        return false;
    }
    const QFileInfo disk(filePath_);
    return disk.isFile() && disk.isWritable() && !disk.isSymLink() && !changedOnDisk();
}

bool CodeEditor::applyAdoption(const AdoptionFile& file, int revision, const QList<AdoptionEdit>& edits) {
    if (textRevision() != revision || !canAdopt(file) || !validAdoptionEdits(currentText(), edits)) {
        return false;
    }
    QList<LspTextEdit> changes;
    for (const auto& edit : edits) {
        const int end = edit.start + static_cast<int>(edit.before.size());
        changes.append({{lspPosition(edit.start), lspPosition(end)}, edit.after});
    }
    beginOthersChange();
    applyTextEdits(changes);
    endOthersChange();
    return true;
}

void CodeEditor::replaceDocumentText(const QString& text) {
    if (primary_) {
        primary_->replaceDocumentText(text);
        return;
    }
    if (isReadOnly() || isSaving() || text == currentText()) {
        return;
    }
    if (!largeFile_ && text.size() < kBackgroundFileBytes && currentText().size() < kBackgroundFileBytes) {
        replaceAllText(text);
        return;
    }
    adoptLargeFile();
    largeFile_->restore(text);
}

void CodeEditor::replaceAllText(const QString& text) {
    if ((largeFile() != nullptr && isReadOnly()) || text == mirror_->text()) {
        return;
    }
    const int line = textCursor().blockNumber();
    const int scroll = verticalScrollBar()->value();
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    cursor.select(QTextCursor::Document);
    cursor.insertText(text);
    cursor.endEditBlock();
    goTo({line, 0});
    verticalScrollBar()->setValue(scroll);
}

void CodeEditor::setDiagnostics(const QList<Diagnostic>& diagnostics) {
    diagnostics_ = diagnostics;
    diagnosticSelections_.clear();
    const Theme& theme = currentTheme();
    for (const Diagnostic& diagnostic : diagnostics_) {
        const int start = positionAt(diagnostic.range.start);
        int end = positionAt(diagnostic.range.end);
        if (end <= start) {
            // 空範圍至少畫一個字元，否則看不到 / An empty range still underlines one character.
            end = std::min(start + 1, document()->characterCount() - 1);
        }
        const QColor color = diagnostic.severity == DiagnosticSeverity::Error     ? theme.errorUnderline
                             : diagnostic.severity == DiagnosticSeverity::Warning ? theme.warningUnderline
                                                                                  : theme.infoUnderline;
        diagnosticSelections_.append(underline(document(), start, end, color));
    }
    refreshExtraSelections();
    emit markersChanged();
}

void CodeEditor::setSearchMatches(const QList<QTextCursor>& matches) {
    searchSelections_.clear();
    for (const QTextCursor& match : matches) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = match;
        selection.format.setBackground(currentTheme().searchHit);
        searchSelections_.append(selection);
    }
    refreshExtraSelections();
    emit markersChanged();
}

QList<int> CodeEditor::searchMatchLines() const {
    QList<int> lines;
    lines.reserve(searchSelections_.size());
    for (const QTextEdit::ExtraSelection& selection : searchSelections_) {
        lines.append(selection.cursor.blockNumber());
    }
    return lines;
}

const Diagnostic* CodeEditor::diagnosticAt(int position) const {
    for (const Diagnostic& diagnostic : diagnostics_) {
        const int start = positionAt(diagnostic.range.start);
        const int end = std::max(positionAt(diagnostic.range.end), start + 1);
        if (position >= start && position <= end) {
            return &diagnostic;
        }
    }
    return nullptr;
}

void CodeEditor::applyTheme() {
    const Theme& theme = currentTheme();
    QPalette editorPalette = palette();
    editorPalette.setColor(QPalette::Base, theme.editorBackground);
    editorPalette.setColor(QPalette::Text, theme.editorForeground);
    editorPalette.setColor(QPalette::Highlight, theme.selection);
    editorPalette.setColor(QPalette::HighlightedText, theme.editorForeground);
    setPalette(editorPalette);
    if (highlighter_ != nullptr) {
        highlighter_->setFormats(theme.tokens);
    }
    // 已算好的標示帶著舊顏色，重算一次 / Marks already computed carry the old colours; compute them again.
    for (QTextEdit::ExtraSelection& selection : searchSelections_) {
        selection.format.setBackground(theme.searchHit);
    }
    setDiagnostics(diagnostics_);
    updateBracketMatch();
    refreshExtraSelections();
    lineNumberArea_->update();
}

void CodeEditor::applyEditorFont() {
    setFont(editorFont());
    setTabStopDistance(fontMetrics().horizontalAdvance(u' ') * indentWidth_);
    updateLineNumberAreaWidth();
    lineNumberArea_->update();
}

void CodeEditor::wheelEvent(QWheelEvent* event) {
    // Ctrl+滾輪縮放所有編輯器的字型，和 PyCharm 開啟這個選項時一樣
    // Ctrl+wheel zooms the font of every editor, as PyCharm does with that option on.
    if ((event->modifiers() & Qt::ControlModifier) != 0) {
        const int delta = event->angleDelta().y();
        if (delta > 0) {
            ThemeManager::instance().zoomIn();
        } else if (delta < 0) {
            ThemeManager::instance().zoomOut();
        }
        event->accept();
        return;
    }
    QPlainTextEdit::wheelEvent(event);
}

void CodeEditor::refreshExtraSelections() {
    QList<QTextEdit::ExtraSelection> selections;
    QTextEdit::ExtraSelection currentLine;
    currentLine.format.setBackground(currentTheme().currentLine);
    currentLine.format.setProperty(QTextFormat::FullWidthSelection, true);
    currentLine.cursor = textCursor();
    currentLine.cursor.clearSelection();
    selections.append(currentLine);
    if (executionLine_ >= 0) {
        const QTextBlock block = document()->findBlockByNumber(executionLine_);
        if (block.isValid()) {
            QTextEdit::ExtraSelection execution;
            execution.format.setBackground(currentTheme().executionLine);
            execution.format.setProperty(QTextFormat::FullWidthSelection, true);
            execution.cursor = QTextCursor(block);
            selections.append(execution);
        }
    }
    selections.append(searchSelections_);
    for (const QList<QTextEdit::ExtraSelection>& layer : std::as_const(highlightLayers_)) {
        selections.append(layer);
    }
    selections.append(bracketSelections_);
    selections.append(diagnosticSelections_);
    setExtraSelections(selections);
}

void CodeEditor::updateBracketMatch() {
    bracketSelections_.clear();
    const QString& text = mirror_->text();
    const int position = textCursor().position();
    // 先看游標後面的字元，再看前面的 / The character after the cursor first, then the one before.
    int at = -1;
    if (position < text.size() && (kOpening.contains(text[position]) || kClosing.contains(text[position]))) {
        at = position;
    } else if (position > 0 && (kOpening.contains(text[position - 1]) || kClosing.contains(text[position - 1]))) {
        at = position - 1;
    }
    if (at < 0) {
        return;
    }
    const QChar bracket = text[at];
    const bool forward = kOpening.contains(bracket);
    const QChar partner = forward ? kClosing[kOpening.indexOf(bracket)] : kOpening[kClosing.indexOf(bracket)];
    int depth = 0;
    const int step = forward ? 1 : -1;
    const int limit = forward ? std::min<int>(static_cast<int>(text.size()), at + kBracketScanLimit)
                              : std::max(-1, at - kBracketScanLimit);
    for (int i = at; i != limit; i += step) {
        if (text[i] == bracket) {
            ++depth;
        } else if (text[i] == partner && --depth == 0) {
            for (const int index : {at, i}) {
                QTextEdit::ExtraSelection selection;
                selection.cursor = QTextCursor(document());
                selection.cursor.setPosition(index);
                selection.cursor.setPosition(index + 1, QTextCursor::KeepAnchor);
                selection.format.setBackground(currentTheme().matchingBracket);
                bracketSelections_.append(selection);
            }
            return;
        }
    }
}

int CodeEditor::lineNumberAreaWidth() const {
    const int last = blockCount() + (isPaged() ? largeFile()->sourcePosition({}).line : 0);
    const int digits = std::max(kMinimumDigits, static_cast<int>(QString::number(last).size()));
    const int numbers = lineNumbersVisible_ ? fontMetrics().horizontalAdvance(u'9') * digits : 0;
    return annotationWidth_ + gutterPixels(this, kLineNumberPadding) * 2 + numbers + runColumnWidth_ + foldColumnWidth(this);
}

void CodeEditor::setAnnotations(const QStringList& perLine) {
    annotations_ = perLine;
    // 欄寬取最長的那一行，再留一點空隙 / The column is as wide as the longest entry, plus a gap.
    int widest = 0;
    for (const QString& text : annotations_) {
        widest = std::max(widest, fontMetrics().horizontalAdvance(text));
    }
    annotationWidth_ = annotations_.isEmpty() ? 0 : widest + gutterPixels(this, kLineNumberPadding);
    updateLineNumberAreaWidth();
    lineNumberArea_->update();
}

void CodeEditor::paintBreakpoint(QPainter& painter, int line, int top) const {
    if (breakpoints_ == nullptr || !breakpoints_->contains(filePath_, line)) {
        return;
    }
    // 一般中斷點是實心圓；只記錄訊息的是菱形；有條件的中間有點；全部停用時畫空心
    // A plain breakpoint is a filled circle, a logging one a diamond, a conditional one has a centre
    // dot, and all of them are hollow while breakpoints are muted.
    const Theme& theme = currentTheme();
    const BreakpointOptions options = breakpoints_->options(filePath_, line);
    const int diameter = gutterPixels(this, kBreakpointDiameter);
    const QRectF box(annotationWidth_ + gutterPixels(this, kBreakpointMargin), top + (fontMetrics().height() - diameter) / 2.0,
                     diameter, diameter);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool hollow = breakpoints_->isMuted() || !options.enabled;
    painter.setPen(hollow ? QPen(theme.breakpoint) : Qt::NoPen);
    painter.setBrush(hollow ? Qt::NoBrush : QBrush(theme.breakpoint));
    if (!options.logMessage.isEmpty()) {
        const QPointF centre = box.center();
        const double half = box.width() / 2;
        const QPointF diamond[] = {{centre.x(), centre.y() - half}, {centre.x() + half, centre.y()},
                                   {centre.x(), centre.y() + half}, {centre.x() - half, centre.y()}};
        painter.drawPolygon(diamond, static_cast<int>(std::size(diamond)));
    } else {
        painter.drawEllipse(box);
    }
    if (!options.condition.isEmpty() || !options.hitCondition.isEmpty()) {
        constexpr double kDotRatio = 0.3;
        const double dot = box.width() * kDotRatio;
        painter.setBrush(theme.gutterBackground);
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(box.center(), dot / 2, dot / 2);
    }
}

void CodeEditor::lineNumberAreaMenu(QContextMenuEvent* event) {
    const int line = lineAtGutterY(event->pos().y());
    if (line >= 0) {
        emit gutterMenuRequested(line, event->globalPos());
    }
}

void CodeEditor::updateLineNumberAreaWidth() {
    setViewportMargins(lineNumberAreaWidth(), 0, rightPanelWidth(), bottomPanelHeight());
}

void CodeEditor::updateLineNumberArea(const QRect& rect, int dy) {
    if (dy != 0) {
        lineNumberArea_->scroll(0, dy);
    } else {
        lineNumberArea_->update(0, rect.y(), lineNumberArea_->width(), rect.height());
    }
    if (rect.contains(viewport()->rect())) {
        updateLineNumberAreaWidth();
    }
}

void CodeEditor::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    refreshViewportMargins();
}

void CodeEditor::paintLineNumbers(QPaintEvent* event) {
    const Theme& theme = currentTheme();
    QPainter painter(lineNumberArea_);
    painter.fillRect(event->rect(), theme.gutterBackground);
    painter.setFont(font());
    const int currentBlock = textCursor().blockNumber();
    QTextBlock block = firstVisibleBlock();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    // 行號右邊留一欄畫摺疊標記 / A column right of the numbers holds the fold markers.
    const int width = lineNumberArea_->width() - gutterPixels(this, kLineNumberPadding) - foldColumnWidth(this);
    const int numbersRight = width - runColumnWidth_;
    const int annotationLeft = gutterPixels(this, kBreakpointMargin);
    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            if (block.layout()->lineCount() > 0) {
                top += qRound(block.layout()->lineAt(0).position().y());
            }
            if (block.blockNumber() < annotations_.size()) {
                painter.setPen(theme.mutedForeground);
                painter.drawText(annotationLeft, top, annotationWidth_, fontMetrics().height(), Qt::AlignLeft,
                                 annotations_[block.blockNumber()]);
            }
            paintBreakpoint(painter, block.blockNumber(), top);
            if (lineNumbersVisible_) {
                painter.setPen(block.blockNumber() == currentBlock ? theme.lineNumberCurrent : theme.lineNumber);
                painter.drawText(0, top, numbersRight, fontMetrics().height(), Qt::AlignRight,
                                 QString::number(block.blockNumber() + 1 + (isPaged() ? largeFile()->sourcePosition({}).line : 0)));
            }
            paintLineChange(painter, block.blockNumber(), top, bottom);
            for (const GutterPainter& extra : std::as_const(gutterPainters_)) {
                extra(painter, block.blockNumber(), QRect(0, top, lineNumberArea_->width(), bottom - top));
            }
            folding_->paintMarker(painter, block.blockNumber(),
                                  QRect(width, top, foldColumnWidth(this), fontMetrics().height()));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
    }
}

void CodeEditor::setBreakpointStore(BreakpointStore* store) {
    breakpoints_ = store;
    connect(store, &BreakpointStore::changed, this, [this](const QString& path) {
        if (pathKey(path) == pathKey(filePath_)) {
            lineNumberArea_->update();
        }
    });
    // 中斷點跟著文字走：每次編輯都把這個檔的行號平移（只由主要編輯器做，分割檢視不重複）
    // Breakpoints stay with their text: every edit shifts this file's lines (the primary does it;
    // a split view must not shift them twice).
    if (primary_ != nullptr) {
        return;
    }
    connect(mirror_, &DocumentMirror::changed, this, [this](const DocumentChange& change) {
        if (breakpoints_ == nullptr || filePath_.isEmpty()) {
            return;
        }
        if (!breakpoints_->lines(filePath_).isEmpty()) {
            breakpoints_->applyEdit(filePath_, {change.start.row, change.start.column, change.oldEnd.row,
                                                change.newEnd.row, change.removedText.isEmpty()});
        }
    });
}

void CodeEditor::toggleBreakpoint() {
    if (breakpoints_ != nullptr && !filePath_.isEmpty()) {
        breakpoints_->toggle(filePath_, textCursor().blockNumber());
    }
}

int CodeEditor::lineAtGutterY(int y) const {
    // 點在哪一行：從第一個可見區塊往下找 / Which line was clicked: walk down from the first visible block.
    for (QTextBlock block = firstVisibleBlock(); block.isValid(); block = block.next()) {
        const QRectF bounds = blockBoundingGeometry(block).translated(contentOffset());
        if (bounds.top() > y) {
            break;
        }
        if (block.isVisible() && y < bounds.bottom()) {
            return block.blockNumber();
        }
    }
    return -1;
}

void CodeEditor::lineNumberAreaPressed(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        return;
    }
    // 點在摺疊標記那一欄就切換摺疊，其餘位置切換中斷點
    // A click in the fold-marker column toggles the fold; anywhere else toggles a breakpoint.
    const int markerLeft = lineNumberArea_->width() - gutterPixels(this, kLineNumberPadding) - foldColumnWidth(this);
    const QPoint point = event->position().toPoint();
    // 點在註記欄（Git blame）顯示那個提交 / A click in the annotation column (Git blame) shows that commit.
    if (point.x() < annotationWidth_) {
        if (const int line = lineAtGutterY(point.y()); line >= 0) {
            emit annotationClicked(line);
        }
        return;
    }
    if (runColumnClick_ && point.x() >= markerLeft - runColumnWidth_ && point.x() < markerLeft) {
        const int line = lineAtGutterY(point.y());
        if (line >= 0 && runColumnClick_(line, lineNumberArea_->mapToGlobal(point))) {
            return;
        }
    }
    if (point.x() >= markerLeft && point.x() < markerLeft + foldColumnWidth(this)) {
        const int line = lineAtGutterY(point.y());
        if (line >= 0 && folding_->isFoldStart(line)) {
            folding_->toggle(line);
            return;
        }
    }
    if (breakpoints_ == nullptr || filePath_.isEmpty()) {
        return;
    }
    if (const int line = lineAtGutterY(point.y()); line >= 0) {
        breakpoints_->toggle(filePath_, line);
    }
}

void CodeEditor::setLineChanges(const QList<LineChange>& changes) {
    if (changes == lineChanges_) {
        return;
    }
    lineChanges_ = changes;
    lineMarks_.assign(static_cast<std::size_t>(blockCount()), kNoMark);
    deletionLines_.clear();
    for (const LineChange& change : changes) {
        if (change.kind == LineChangeKind::Deleted) {
            deletionLines_.push_back(change.line);
            continue;
        }
        const std::uint8_t mark = change.kind == LineChangeKind::Added ? kAddedMark : kModifiedMark;
        for (int line = change.line; line < change.line + change.count && line < blockCount(); ++line) {
            lineMarks_[static_cast<std::size_t>(line)] = mark;
        }
    }
    lineNumberArea_->update();    emit markersChanged();
}

void CodeEditor::paintLineChange(QPainter& painter, int blockNumber, int top, int bottom) const {
    const Theme& theme = currentTheme();
    const int barWidth = gutterPixels(this, kChangeBarWidth);
    const int markSize = gutterPixels(this, kDeletionMarkSize);
    const int x = lineNumberArea_->width() - barWidth - gutterPixels(this, kChangeBarMargin);
    const std::size_t index = static_cast<std::size_t>(blockNumber);
    if (index < lineMarks_.size() && lineMarks_[index] != kNoMark) {
        painter.fillRect(x, top, barWidth, bottom - top,
                         lineMarks_[index] == kAddedMark ? theme.vcsAdded : theme.vcsModified);
    }
    // 刪除標記畫在下一行的上緣；刪的是結尾時畫在最後一行的下緣
    // A deletion is marked at the top edge of the next line, or the bottom edge of the last line
    // when the end was deleted.
    const bool last = blockNumber == blockCount() - 1;
    for (const int line : deletionLines_) {
        if (line == blockNumber || (last && line > blockNumber)) {
            const int y = line == blockNumber ? top : bottom;
            const QPoint triangle[] = {{x, y - markSize}, {x + markSize, y}, {x, y + markSize}};
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme.vcsDeleted);
            painter.drawPolygon(triangle, static_cast<int>(std::size(triangle)));
        }
    }
}

void CodeEditor::setExecutionLine(int line) {
    if (executionLine_ != line) {
        executionLine_ = line;
        refreshExtraSelections();
    }
}

QString CodeEditor::commentPrefix() const {
    // 註解符號來自語言外掛；沒有語言的文件（未存的新檔）用 #
    // The comment marker comes from the language plugin; a document without a language uses #.
    if (languageId_.isEmpty()) {
        return QStringLiteral("#");
    }
    const LanguageDefinition* language = LanguageRegistry::instance().byId(languageId_);
    return language != nullptr ? language->lineComment : QString();
}

void CodeEditor::toggleBlockComment(const QString& open, const QString& close) {
    QTextCursor cursor = textCursor();
    const auto [first, last] = selectedBlocks(cursor);
    const QString firstText = first.text();
    const QString lastText = last.text();
    const qsizetype indent = leadingWhitespace(firstText).size();
    const QString trimmedLast = lastText.trimmed();
    const bool commented = firstText.mid(indent).startsWith(open) && trimmedLast.endsWith(close);
    const int closeAt = last.position() + static_cast<int>(lastText.lastIndexOf(close));
    cursor.beginEditBlock();
    QTextCursor edit(document());
    if (commented) {
        // 先刪結尾再刪開頭，前面的位置才不會移動 / Remove the end first so the start position stays valid.
        edit.setPosition(closeAt);
        edit.setPosition(closeAt + static_cast<int>(close.size()), QTextCursor::KeepAnchor);
        edit.removeSelectedText();
        edit.setPosition(first.position() + static_cast<int>(indent));
        edit.setPosition(first.position() + static_cast<int>(indent + open.size()), QTextCursor::KeepAnchor);
        edit.removeSelectedText();
    } else {
        edit.setPosition(last.position() + static_cast<int>(lastText.size()));
        edit.insertText(close);
        edit.setPosition(first.position() + static_cast<int>(indent));
        edit.insertText(open);
    }
    cursor.endEditBlock();
}

void CodeEditor::toggleComment() {
    const QString prefix = commentPrefix();
    if (prefix.isEmpty()) {
        // 只有區塊註解的語言（HTML、CSS、Markdown）把選取的行包起來
        // Languages with only block comments (HTML, CSS, Markdown) wrap the selected lines.
        const LanguageDefinition* language = LanguageRegistry::instance().byId(languageId_);
        if (language != nullptr && !language->blockCommentStart.isEmpty()) {
            toggleBlockComment(language->blockCommentStart, language->blockCommentEnd);
        }
        return;
    }
    QTextCursor cursor = textCursor();
    const auto [first, last] = selectedBlocks(cursor);
    // 所有非空行都已註解時取消註解，否則在最小縮排處加上註解
    // Uncomment when every non-empty line is commented; otherwise comment at the smallest indentation.
    bool allCommented = true;
    qsizetype indent = -1;
    for (QTextBlock block = first;; block = block.next()) {
        const QString line = block.text();
        if (!line.trimmed().isEmpty()) {
            const QString lead = leadingWhitespace(line);
            indent = indent < 0 ? lead.size() : std::min(indent, lead.size());
            allCommented = allCommented && line.mid(lead.size()).startsWith(prefix);
        }
        if (block == last) {
            break;
        }
    }
    if (indent < 0) {
        return;
    }
    cursor.beginEditBlock();
    for (QTextBlock block = first;; block = block.next()) {
        const QString line = block.text();
        if (!line.trimmed().isEmpty()) {
            QTextCursor edit(block);
            if (allCommented) {
                const qsizetype at = leadingWhitespace(line).size();
                const qsizetype length = prefix.size() + (line.mid(at + prefix.size()).startsWith(u' ') ? 1 : 0);
                edit.setPosition(block.position() + static_cast<int>(at));
                edit.setPosition(block.position() + static_cast<int>(at + length), QTextCursor::KeepAnchor);
                edit.removeSelectedText();
            } else {
                edit.setPosition(block.position() + static_cast<int>(indent));
                edit.insertText(prefix + u' ');
            }
        }
        if (block == last) {
            break;
        }
    }
    cursor.endEditBlock();
}

void CodeEditor::duplicateLine() {
    QTextCursor cursor = textCursor();
    cursor.beginEditBlock();
    if (cursor.hasSelection()) {
        const QString selected = cursor.selectedText();
        const int end = cursor.selectionEnd();
        cursor.setPosition(end);
        cursor.insertText(selected);
    } else {
        const QTextBlock block = cursor.block();
        const int column = cursor.positionInBlock();
        cursor.movePosition(QTextCursor::EndOfBlock);
        cursor.insertText(u'\n' + block.text());
        cursor.setPosition(cursor.block().position() + column);
        setTextCursor(cursor);
    }
    cursor.endEditBlock();
}

void CodeEditor::deleteLines() {
    QTextCursor cursor = textCursor();
    const auto [first, last] = selectedBlocks(cursor);
    cursor.beginEditBlock();
    cursor.setPosition(first.position());
    if (last.next().isValid()) {
        cursor.setPosition(last.next().position(), QTextCursor::KeepAnchor);
    } else {
        // 最後一行：連同前面的換行一起刪 / The last line: take the line break before it too.
        if (first.previous().isValid()) {
            cursor.setPosition(first.previous().position() + first.previous().length() - 1);
        }
        cursor.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
    }
    cursor.removeSelectedText();
    cursor.endEditBlock();
}

void CodeEditor::moveLines(int direction) {
    QTextCursor cursor = textCursor();
    const auto [first, last] = selectedBlocks(cursor);
    const QTextBlock neighbour = direction < 0 ? first.previous() : last.next();
    if (!neighbour.isValid()) {
        return;
    }
    const int anchorOffset = cursor.anchor() - first.position();
    const int positionOffset = cursor.position() - first.position();
    QStringList lines;
    for (QTextBlock block = first;; block = block.next()) {
        lines.append(block.text());
        if (block == last) {
            break;
        }
    }
    const QString moved = lines.join(u'\n');
    // 編輯之後區塊物件可能失效，所以先記下位置與文字
    // Block handles may go stale once edited, so positions and text are taken first.
    const QString neighbourText = neighbour.text();
    const QTextBlock top = direction < 0 ? neighbour : first;
    const QTextBlock bottom = direction < 0 ? last : neighbour;
    const int topPosition = top.position();
    const int bottomEnd = bottom.position() + bottom.length() - 1;
    QTextCursor edit(document());
    edit.beginEditBlock();
    edit.setPosition(topPosition);
    edit.setPosition(bottomEnd, QTextCursor::KeepAnchor);
    edit.insertText(direction < 0 ? moved + u'\n' + neighbourText : neighbourText + u'\n' + moved);
    edit.endEditBlock();
    const int newFirst = direction < 0 ? topPosition : topPosition + static_cast<int>(neighbourText.size()) + 1;
    QTextCursor restored(document());
    restored.setPosition(newFirst + anchorOffset);
    restored.setPosition(newFirst + positionOffset, QTextCursor::KeepAnchor);
    setTextCursor(restored);
}

bool CodeEditor::opensIndentedBlock(const QString& lineBefore) const {
    // 語言外掛的 indentAfter（例如 Python 的行尾冒號）決定下一行要不要多縮排
    // The language plugin's indentAfter (a trailing colon in Python, say) decides whether the next
    // line is indented one step deeper.
    const LanguageDefinition* language = LanguageRegistry::instance().byId(languageId_);
    if (language == nullptr || language->indentAfter.isEmpty()) {
        return false;
    }
    static QHash<QString, QRegularExpression> compiled;
    auto it = compiled.find(language->indentAfter);
    if (it == compiled.end()) {
        it = compiled.insert(language->indentAfter, QRegularExpression(language->indentAfter));
    }
    return it->isValid() && it->match(lineBefore).hasMatch();
}

void CodeEditor::insertNewline() {
    QTextCursor cursor = textCursor();
    const QString line = cursor.block().text();
    const QString before = line.left(cursor.positionInBlock());
    QString indent = leadingWhitespace(line);
    if (indent.size() > before.size()) {
        indent = before;
    }
    const QString trimmed = before.trimmed();
    const QString opener = trimmed.isEmpty() ? QString() : trimmed.right(1);
    const bool opensBlock = (!opener.isEmpty() && kOpening.contains(opener)) || opensIndentedBlock(before);
    const QChar next = cursor.positionInBlock() < line.size() ? line[cursor.positionInBlock()] : QChar();
    cursor.beginEditBlock();
    cursor.removeSelectedText();
    if (opensBlock && !opener.isEmpty() && kOpening.contains(opener) && kClosing.indexOf(next) == kOpening.indexOf(opener[0])) {
        // 在一對括號之間換行：括號各佔一行，游標在中間縮排的那一行
        // Enter between a pair of brackets: each bracket on its own line, the cursor indented in between.
        cursor.insertText(u'\n' + indent + indentUnit() + u'\n' + indent);
        cursor.movePosition(QTextCursor::Up);
        cursor.movePosition(QTextCursor::EndOfBlock);
    } else {
        if (opensBlock) {
            indent += indentUnit();
        } else if (languageId_ == "python") {
            static const QStringList dedenters = {"return", "pass", "raise", "break", "continue"};
            const QString firstWord = trimmed.section(u' ', 0, 0);
            if (dedenters.contains(firstWord) && indent.endsWith(u'\t')) {
                indent.chop(1);
            } else if (dedenters.contains(firstWord) && indent.size() >= indentWidth_) {
                indent.chop(indentWidth_);
            }
        }
        cursor.insertText(u'\n' + indent);
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
    ensureCursorVisible();
}

void CodeEditor::startNewLine() {
    QTextCursor cursor = textCursor();
    cursor.clearSelection();
    cursor.movePosition(QTextCursor::EndOfBlock);
    setTextCursor(cursor);
    insertNewline();
}

void CodeEditor::startNewLineBefore() {
    QTextCursor cursor = textCursor();
    const QString indent = leadingWhitespace(cursor.block().text());
    cursor.clearSelection();
    cursor.beginEditBlock();
    cursor.movePosition(QTextCursor::StartOfBlock);
    cursor.insertText(indent + u'\n');
    cursor.movePosition(QTextCursor::Up);
    cursor.movePosition(QTextCursor::EndOfBlock);
    cursor.endEditBlock();
    setTextCursor(cursor);
    ensureCursorVisible();
}

void CodeEditor::setReservedShortcuts(const QList<QKeySequence>& shortcuts) {
    reservedShortcuts() = shortcuts;
}

bool CodeEditor::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        // 工具視窗的快速動作和編輯器的上方插入行共用快捷鍵。
        // The tool-window picker shares a key with inserting a line above in the editor.
        if ((keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)
            && (keyEvent->modifiers() & ~Qt::KeypadModifier) == (Qt::ControlModifier | Qt::AltModifier)) {
            event->accept();
            return true;
        }
        const QKeySequence pressed(keyEvent->keyCombination());
        if (reservedShortcuts().contains(pressed)) {
            // 不接受覆寫，讓視窗的動作接手 / Decline the override so the window's action takes the key.
            event->ignore();
            return false;
        }
    }
    return QPlainTextEdit::event(event);
}

void CodeEditor::insertFromMimeData(const QMimeData* source) {
    if (isReadOnly()) {
        return;
    }
    QTextCursor cursor = textCursor();
    const QString text = source->hasText() ? source->text() : QString();
    if (!indentOnPaste_ || !text.contains(u'\n') || languageId_ == "markdown" || languageId_.isEmpty()) {
        QPlainTextEdit::insertFromMimeData(source);
        return;
    }
    // 游標在縮排裡就縮排到游標處，否則跟這一行的縮排對齊
    // Indent to the caret when it sits in the indentation, otherwise to this line's indentation.
    QTextCursor start(document());
    start.setPosition(cursor.selectionStart());
    const QString line = start.block().text();
    const QString before = line.left(start.positionInBlock());
    const QString target = before.trimmed().isEmpty() ? before : leadingWhitespace(line);
    QString normalised = text;
    normalised.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    cursor.insertText(reindentPastedText(normalised, target, indentWidth_));
    setTextCursor(cursor);
    ensureCursorVisible();
}

void CodeEditor::indentSelection(int direction) {
    QTextCursor cursor = textCursor();
    const auto [first, last] = selectedBlocks(cursor);
    cursor.beginEditBlock();
    for (QTextBlock block = first;; block = block.next()) {
        QTextCursor edit(block);
        if (direction > 0) {
            edit.insertText(indentUnit());
        } else {
            const QString lead = leadingWhitespace(block.text());
            const qsizetype remove = lead.startsWith(u'\t') ? 1 : std::min<qsizetype>(indentWidth_, lead.size());
            edit.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, static_cast<int>(remove));
            edit.removeSelectedText();
        }
        if (block == last) {
            break;
        }
    }
    cursor.endEditBlock();
}

bool CodeEditor::smartBackspace() {
    QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) {
        return false;
    }
    const QString line = cursor.block().text();
    const int column = cursor.positionInBlock();
    const QString& text = mirror_->text();
    const int position = cursor.position();
    // 刪掉一對空括號或引號的左半邊時，右半邊一起刪
    // Deleting the left half of an empty pair removes the right half too.
    if (position > 0 && position < text.size()) {
        const QChar left = text[position - 1];
        const QChar right = text[position];
        const qsizetype opening = kOpening.indexOf(left);
        if ((opening >= 0 && kClosing[opening] == right) || ((left == u'"' || left == u'\'') && left == right)) {
            cursor.beginEditBlock();
            cursor.deletePreviousChar();
            cursor.deleteChar();
            cursor.endEditBlock();
            return true;
        }
    }
    // 在縮排裡按退格，一次退到上一個縮排位置 / In indentation, backspace goes back a whole indent step.
    if (column > 0 && line.left(column).trimmed().isEmpty()) {
        const int remove = line[column - 1] == u'\t' ? 1 : (column % indentWidth_ == 0 ? indentWidth_ : column % indentWidth_);
        cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, remove);
        cursor.removeSelectedText();
        return true;
    }
    return false;
}

void CodeEditor::smartHome(bool select) {
    QTextCursor cursor = textCursor();
    const int indent = static_cast<int>(leadingWhitespace(cursor.block().text()).size());
    const int target = cursor.positionInBlock() == indent ? 0 : indent;
    cursor.setPosition(cursor.block().position() + target, select ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
    setTextCursor(cursor);
}

bool CodeEditor::handleAutoPair(const QString& text) {
    if (text.size() != 1) {
        return false;
    }
    const QChar ch = text[0];
    QTextCursor cursor = textCursor();
    const QString& content = mirror_->text();
    const int position = cursor.position();
    const QChar next = position < content.size() ? content[position] : QChar();
    // 打的是右括號或引號，而它剛好就在游標後面：直接跳過
    // Typing a closing bracket or quote that is already right after the cursor: step over it.
    if ((kClosing.contains(ch) || ch == u'"' || ch == u'\'') && next == ch && !cursor.hasSelection()) {
        cursor.movePosition(QTextCursor::Right);
        setTextCursor(cursor);
        return true;
    }
    const qsizetype opening = kOpening.indexOf(ch);
    const bool quote = ch == u'"' || ch == u'\'';
    if (opening < 0 && !quote) {
        return false;
    }
    const bool nextAllowsPair = next.isNull() || next.isSpace() || kClosing.contains(next) || next == u',' || next == u':';
    const QChar previous = position > 0 ? content[position - 1] : QChar();
    if (!nextAllowsPair || (quote && isIdentifierChar(previous))) {
        return false;
    }
    const QChar closing = quote ? ch : kClosing[opening];
    cursor.beginEditBlock();
    if (cursor.hasSelection()) {
        const QString selected = cursor.selectedText();
        cursor.insertText(ch + selected + closing);
    } else {
        cursor.insertText(QString(ch) + closing);
        cursor.movePosition(QTextCursor::Left);
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
    return true;
}

bool CodeEditor::handleSpecialKey(QKeyEvent* event) {
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const int key = event->key();
    if (key == Qt::Key_Space && modifiers == Qt::ControlModifier) {
        emit completionShortcut();
        return true;
    }
    const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
    if (enter && modifiers == Qt::NoModifier) {
        insertNewline();
        return true;
    }
    // PyCharm 的 Start New Line（Shift+Enter）與 Start New Line Before Current（Ctrl+Alt+Enter）
    // PyCharm's Start New Line (Shift+Enter) and Start New Line Before Current (Ctrl+Alt+Enter).
    if (enter && modifiers == Qt::ShiftModifier) {
        startNewLine();
        return true;
    }
    if (enter && modifiers == (Qt::ControlModifier | Qt::AltModifier)) {
        startNewLineBefore();
        return true;
    }
    if (key == Qt::Key_Tab && modifiers == Qt::NoModifier) {
        QTextCursor cursor = textCursor();
        const bool css = languageId_ == "css" || languageId_ == "scss" || languageId_ == "less";
        if ((css || languageId_ == "html") && !cursor.hasSelection() && cursor.atBlockEnd()
            && cursor.block().length() <= kEmmetMaxLine + 1) {
            const auto line = cursor.block().text();
            if (const auto expanded = css ? expandCssLine(line) : expandHtmlLine(line, indentUnit())) {
                const int start = cursor.block().position();
                cursor.setPosition(start, QTextCursor::KeepAnchor);
                cursor.beginEditBlock();
                cursor.insertText(expanded->text);
                cursor.endEditBlock();
                cursor.setPosition(start + expanded->caret);
                setTextCursor(cursor);
                return true;
            }
        }
        if (cursor.hasSelection() && cursor.document()->findBlock(cursor.selectionStart()) != cursor.document()->findBlock(cursor.selectionEnd())) {
            indentSelection(1);
        } else {
            const int column = cursor.positionInBlock();
            insertPlainText(useTabs_ ? QStringLiteral("\t") : QString(indentWidth_ - column % indentWidth_, u' '));
        }
        return true;
    }
    if (key == Qt::Key_Backtab) {
        indentSelection(-1);
        return true;
    }
    if (key == Qt::Key_Backspace && modifiers == Qt::NoModifier) {
        return smartBackspace();
    }
    if (key == Qt::Key_Home && (modifiers == Qt::NoModifier || modifiers == Qt::ShiftModifier)) {
        smartHome(modifiers == Qt::ShiftModifier);
        return true;
    }
    if (modifiers == Qt::NoModifier || modifiers == Qt::ShiftModifier) {
        return handleAutoPair(event->text());
    }
    return false;
}

void CodeEditor::keyPressEvent(QKeyEvent* event) {
    if (isReadOnly()) {
        QPlainTextEdit::keyPressEvent(event);
        return;
    }
    if (multiCursor_->handleKey(event)) {
        return;
    }
    const int key = event->key();
    const bool popupVisible = completer_ != nullptr && completer_->popup()->isVisible();
    if (popupVisible && (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Escape || key == Qt::Key_Tab
                         || key == Qt::Key_Backtab)) {
        // 交給補全清單處理 / Left for the completion list to handle.
        event->ignore();
        return;
    }
    if (!handleSpecialKey(event)) {
        QPlainTextEdit::keyPressEvent(event);
    }
    const QString text = event->text();
    if (key == Qt::Key_Backspace) {
        emit typed(QStringLiteral("\b"));
    } else if (!text.isEmpty() && text[0].isPrint()) {
        emit typed(text);
    }
}

void CodeEditor::mousePressEvent(QMouseEvent* event) {
    // Alt+Shift+點擊加上或移除一個游標（PyCharm）；一般點擊回到單一游標
    // Alt+Shift+click adds or removes a caret (PyCharm); a plain click goes back to one caret.
    if (event->button() == Qt::LeftButton && event->modifiers() == (Qt::AltModifier | Qt::ShiftModifier)) {
        multiCursor_->toggleCaretAt(cursorForPosition(event->position().toPoint()).position());
        return;
    }
    multiCursor_->clear();
    QPlainTextEdit::mousePressEvent(event);
}

void CodeEditor::paintEvent(QPaintEvent* event) {
    if (!underlays_.isEmpty()) {
        QPainter under(viewport());
        for (const ViewportPainter& paint : std::as_const(underlays_)) {
            paint(under, event->rect());
        }
    }
    QPlainTextEdit::paintEvent(event);
    if (!folding_->hasFolds() && !multiCursor_->isActive() && overlays_.isEmpty()) {
        return;
    }
    QPainter painter(viewport());
    for (const ViewportPainter& paint : std::as_const(overlays_)) {
        paint(painter, event->rect());
    }
    paintFoldPlaceholders(painter);
    multiCursor_->paint(painter);
}

void CodeEditor::paintFoldPlaceholders(QPainter& painter) {
    if (!folding_->hasFolds()) {
        return;
    }
    constexpr int kPlaceholderGap = 6;
    constexpr int kPlaceholderPadding = 4;
    constexpr qreal kCornerRadius = 3.0;
    const QString text = QStringLiteral("…");
    const int height = viewport()->height();
    const int gap = gutterPixels(this, kPlaceholderGap);
    const int padding = gutterPixels(this, kPlaceholderPadding);
    const qreal radius = kCornerRadius * padding / kPlaceholderPadding;
    painter.setFont(font());
    for (QTextBlock block = firstVisibleBlock(); block.isValid(); block = block.next()) {
        const QRectF bounds = blockBoundingGeometry(block).translated(contentOffset());
        if (bounds.top() > height) {
            break;
        }
        if (!block.isVisible() || !folding_->isFolded(block.blockNumber()) || block.layout()->lineCount() == 0) {
            continue;
        }
        // 「…」放在摺起那一行的文字後面，像 PyCharm / The "…" sits after the folded line's text, as in PyCharm.
        const qreal x = bounds.left() + block.layout()->lineAt(0).naturalTextWidth() + gap;
        const qreal y = bounds.top() + block.layout()->lineAt(0).position().y();
        const QRectF box(x, y, fontMetrics().horizontalAdvance(text) + 2 * padding, fontMetrics().height());
        painter.setPen(Qt::NoPen);
        painter.setBrush(darkTheme().matchingBracket);
        painter.drawRoundedRect(box, radius, radius);
        painter.setPen(darkTheme().mutedForeground);
        painter.drawText(box, Qt::AlignCenter, text);
    }
}

void CodeEditor::mouseReleaseEvent(QMouseEvent* event) {
    QPlainTextEdit::mouseReleaseEvent(event);
    if (event->button() == Qt::LeftButton && (event->modifiers() & Qt::ControlModifier) != 0 && !textCursor().hasSelection()) {
        emit definitionRequested(cursorForPosition(event->position().toPoint()).position());
    }
}

bool CodeEditor::viewportEvent(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(event);
        const int position = cursorForPosition(help->pos()).position();
        if (const Diagnostic* diagnostic = diagnosticAt(position)) {
            const QString source = diagnostic->source.isEmpty() ? QString() : QStringLiteral("[%1] ").arg(diagnostic->source);
            QToolTip::showText(help->globalPos(), source + diagnostic->message, this);
        } else {
            emit hoverRequested(position, help->globalPos());
        }
        return true;
    }
    return QPlainTextEdit::viewportEvent(event);
}

}  // namespace je
