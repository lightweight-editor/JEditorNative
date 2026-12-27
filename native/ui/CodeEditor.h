#pragma once

#include "core/GitParse.h"
#include "core/EditorConfig.h"
#include "core/LspTypes.h"
#include "core/OwnEdits.h"

#include <QDateTime>
#include <QList>
#include <QSet>
#include <QPlainTextEdit>
#include <QPointer>
#include <QStringConverter>
#include <QTextEdit>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

class QCompleter;
class QPainter;

namespace je {

struct AdoptionEdit;
struct AdoptionFile;
class BreakpointStore;
class DocumentMirror;
class FoldingController;
class LargeFileEditor;
class MultiCursor;
class SemanticHighlighter;
class SyntaxTree;

/// 程式碼編輯器：行號、縮排、括號配對、註解切換、診斷底線，以及 Tree-sitter 上色。
/// The code editor: line numbers, indentation, bracket matching, comment toggling, diagnostic
/// underlines and Tree-sitter highlighting. Language-server features live in EditorLsp.
class CodeEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    static constexpr int kIndentWidth = 4;

    explicit CodeEditor(QWidget* parent = nullptr);
    /// 分割畫面：同一份文件的第二個檢視。文件、鏡像、語法樹、上色與摺疊都屬於 primary；
    /// 游標、捲動、行號區與標示是這個檢視自己的。primary 關閉時一併刪除。
    /// A split view: a second view of the same document. The document, mirror, syntax tree, colouring
    /// and folds belong to primary; the caret, scrolling, gutter and marks are this view's own. It is
    /// deleted together with primary.
    explicit CodeEditor(CodeEditor* primary, QWidget* parent = nullptr);
    ~CodeEditor() override;

    /// 分割檢視的主要編輯器；本身就是主要編輯器時為空 / The primary editor of a split view, or null for a primary.
    CodeEditor* primaryEditor() const { return primary_; }
    bool isSecondaryView() const { return primary_ != nullptr; }
    QList<CodeEditor*> secondaryViews() const;

    /// 額外的繪製：underText 為真時畫在文字底下（參考線），否則畫在上面（嵌入提示）。
    /// Extra painting: under the text when underText is set (guides), over it otherwise (inlay hints).
    using ViewportPainter = std::function<void(QPainter& painter, const QRect& exposed)>;
    void addViewportPainter(ViewportPainter painter, bool underText);
    /// 行號與摺疊標記之間的執行標記欄 / The run-marker column between the numbers and the fold markers.
    void setRunColumnWidth(int width);
    int runColumnWidth() const { return runColumnWidth_; }
    int runColumnLeft() const;
    using GutterClickHandler = std::function<bool(int line, const QPoint& globalPos)>;
    void setRunColumnClickHandler(GutterClickHandler handler) { runColumnClick_ = std::move(handler); }
    void setLineNumbersVisible(bool visible);
    /// 編輯器底下的一列（導覽列），佔用捲動區的下緣 / A bar under the text (breadcrumbs), taken from the viewport's bottom.
    void setBottomPanel(QWidget* panel);
    /// 文字右邊、垂直捲軸左邊的一欄（Minimap）；nullptr 拿掉 / A column right of the text and left of the vertical
    /// scroll bar (the minimap); nullptr removes it.
    void setRightPanel(QWidget* panel);
    void refreshViewportMargins();
    // 視覺輔助在編輯器外面畫，需要這幾個幾何資訊 / The visual aids paint from outside and need this geometry.
    using QPlainTextEdit::blockBoundingGeometry;
    using QPlainTextEdit::contentOffset;
    using QPlainTextEdit::firstVisibleBlock;

    /// 讀入檔案（UTF-8，不合法時改用系統編碼），保留換行與 BOM 以便原樣存回。
    /// Load a file (UTF-8, or the system encoding when it is not valid UTF-8), remembering its line
    /// endings and BOM so it is saved back the same way.
    /// 大型檔案會先傳回唯讀分頁，等 fileLoaded 後才能編輯。超大型檔案維持唯讀分頁。
    /// Large files return a read-only tab until fileLoaded. Oversized inputs remain paged and read-only.
    bool loadFile(const QString& path, QString* error);
    bool isLargeFile() const;
    bool isLoading() const;
    bool isSaving() const;
    bool isPaged() const;
    /// 大型文件回傳是否已排入背景儲存，完成時發出 saveFinished。
    /// Large documents report whether a save was queued. saveFinished reports completion.
    bool save(QString* error);
    bool saveAs(const QString& path, QString* error);
    /// 這之間緩衝區的變更是代理改的，存檔時不算使用者的。中途使用者打的字也算在裡面，寧可多看一次。
    /// Changes to the buffer between these two are an agent's, and saving does not make them the user's. What the user types meanwhile
    /// is counted with them, which at worst shows it once too often.
    void beginOthersChange();
    void endOthersChange();
    /// 檔案在外面被改名或移動後，跟著換路徑（不寫檔）/ Follow a file renamed or moved elsewhere, without writing.
    void setFilePath(const QString& path);

    /// 磁碟上的檔案在上次讀寫之後是否被別的程式改過 / Whether another program changed the file since we last read or wrote it.
    bool changedOnDisk() const;
    /// 從磁碟重新讀入，保留復原紀錄 / Read the file again from disk, keeping the undo history.
    bool reloadFromDisk(QString* error);
    /// 存檔前是否依設定整理行尾空白與結尾換行（預設開）/ Whether saves clean up trailing whitespace and the final newline.
    void setCleanUpOnSave(bool enabled) { cleanUpOnSave_ = enabled; }

    /// 這個編輯器的縮排寬度（依語言的設定）/ This editor's indent width, from the language's setting.
    int indentWidth() const { return indentWidth_; }
    void setIndentWidth(int width);
    /// 套用 .editorconfig 的規則 / Apply the rules from .editorconfig.
    void applyEditorConfig(const EditorConfigRules& rules);
    bool usesTabs() const { return useTabs_; }

    /// 檔案的編碼（TextEncodings 的名稱）與換行符號 / The file's encoding (a TextEncodings name) and line separator.
    QString encodingName() const { return encodingName_; }
    QString lineSeparator() const { return lineEnding_; }
    /// 用指定編碼重新讀檔（修正亂碼）/ Read the file again with the given encoding, to fix mojibake.
    bool reloadWithEncoding(const QString& name, QString* error);
    /// 下次存檔時改用這個編碼或換行符號 / Use this encoding or line separator from the next save on.
    void convertToEncoding(const QString& name);
    void setLineSeparator(const QString& separator);

    /// 外部功能的標示層（例如即時範本欄位、同名識別字），畫在搜尋結果之後。
    /// Highlight layers owned by other features (live template fields, usages of an identifier),
    /// drawn after search hits.
    enum class HighlightLayer { Usages, TemplateFields, StickyUsages, Assistance, Count };
    void setHighlightLayer(HighlightLayer layer, const QList<QTextEdit::ExtraSelection>& selections);

    /// 在行號區每一行額外畫東西（例如書籤）；cell 是整個行號區那一行 / Extra gutter drawing per line, such as bookmarks.
    using GutterPainter = std::function<void(QPainter& painter, int line, const QRect& cell)>;
    void addGutterPainter(GutterPainter painter);
    QWidget* gutter() const { return lineNumberArea_; }

    /// 設定語言（決定上色、註解符號與縮排規則），用於沒有檔名的文件。
    /// Set the language (highlighting, comment marker, indentation rules) of a document without a file name.
    void setLanguage(const QString& languageId);

    QString filePath() const { return filePath_; }
    QString languageId() const { return languageId_; }
    QString displayName() const;
    DocumentMirror* mirror() const { return mirror_; }
    /// 語法樹；這個語言沒有文法時為空 / The syntax tree, or null when the language has no grammar.
    SyntaxTree* syntaxTree() const { return syntaxTree_; }
    /// 上色器；分割檢視、大檔案與沒有上色規則的語言為空 / The highlighter; null in a split view, a large file or a language
    /// without highlighting.
    SemanticHighlighter* highlighter() const { return highlighter_; }
    FoldingController* folding() const { return folding_; }
    MultiCursor* multiCursor() const { return multiCursor_; }
    /// 文件目前的文字（換行為 \n，不經 toPlainText 的轉換）/ The current text, unconverted.
    const QString& currentText() const;
    int textRevision() const;

    void setDiagnostics(const QList<Diagnostic>& diagnostics);
    const QList<Diagnostic>& diagnostics() const { return diagnostics_; }
    void setSearchMatches(const QList<QTextCursor>& matches);
    /// 目前搜尋結果所在的行（可能重複）/ The lines of the current search hits, repeats included.
    QList<int> searchMatchLines() const;
    /// 行號區右緣的 Git 變更標記 / The Git change markers at the right edge of the line-number area.
    void setLineChanges(const QList<LineChange>& changes);
    const QList<LineChange>& lineChanges() const { return lineChanges_; }

    /// LSP 位置與文件位置互轉 / Convert between LSP positions and document positions.
    int positionAt(const LspPosition& position) const;
    LspPosition lspPosition(int position) const;
    void goTo(const LspPosition& position);

    /// 游標前面那個識別字的起點 / Where the identifier before the cursor starts.
    int identifierStart(int position) const;
    QString wordAt(const QTextCursor& cursor) const;

    /// 以一個復原步驟套用一組編輯 / Apply a set of edits as one undo step.
    void applyTextEdits(QList<LspTextEdit> edits);
    bool canAdopt(const AdoptionFile& file) const;
    bool applyAdoption(const AdoptionFile& file, int revision, const QList<AdoptionEdit>& edits);
    /// 換掉全部文字但保留復原紀錄與游標所在行 / Replace the whole text, keeping undo and the cursor's line.
    void replaceAllText(const QString& text);
    /// 完整替換只留一個復原步驟。大型結果分批套用。
    /// Apply full-document results as a single undo step, using short slices for large changes.
    void replaceDocumentText(const QString& text);

    void setCompleter(QCompleter* completer);

    void toggleComment();
    void duplicateLine();
    void deleteLines();
    void moveLines(int direction);
    /// 在這一行下面（或上面）開新的一行，游標不必先移到行尾 / Open a new line below (or above) this one.
    void startNewLine();
    void startNewLineBefore();

    /// 貼上多行文字時是否縮排到游標處（PyCharm 的 Indent to caret on paste）。
    /// Whether multi-line pastes are indented to the caret (PyCharm's "indent to caret on paste").
    void setIndentOnPaste(bool enabled) { indentOnPaste_ = enabled; }

    /// 主視窗動作的快捷鍵，編輯器不能先攔下 / The window actions' shortcuts, which the editor must not swallow.
    static void setReservedShortcuts(const QList<QKeySequence>& shortcuts);

    int lineNumberAreaWidth() const;
    void paintLineNumbers(QPaintEvent* event);

    /// 除錯：中斷點來自專案共用的 store，行號跟著編輯移動；執行中的行以整行底色標示（-1 表示沒有）。
    /// Debugging: breakpoints come from the project's shared store and follow edits; the execution
    /// line gets a full-width background (-1 for none).
    void setBreakpointStore(BreakpointStore* store);
    void toggleBreakpoint();
    void setExecutionLine(int line);
    int executionLine() const { return executionLine_; }
    void lineNumberAreaPressed(QMouseEvent* event);
    void lineNumberAreaMenu(QContextMenuEvent* event);

    /// 行號左邊的註記欄（例如 Git blame），每行一段文字；空清單表示關閉。編輯後自動清掉。
    /// The annotation column left of the line numbers (Git blame, say), one text per line; an empty
    /// list turns it off. It clears itself on the next edit.
    void setAnnotations(const QStringList& perLine);
    bool hasAnnotations() const { return !annotations_.isEmpty(); }

signals:
    /// 使用者打了字（退格鍵為 "\b"）/ The user typed text ("\b" for backspace).
    void typed(const QString& text);
    void completionShortcut();
    void hoverRequested(int position, const QPoint& globalPos);
    void definitionRequested(int position);
    /// 本機歷史直接使用已讀寫的位元組，避免稍後重讀時錯過快速連續儲存。
    /// History uses the exact bytes read or committed so rapid consecutive saves retain both versions.
    void diskSnapshot(const QString& path, const QByteArray& bytes);
    void fileLoaded();
    void largeFileModeEntered();
    void fileError(const QString& error);
    void saveFinished(bool success);
    void saved(const QString& path);
    /// 使用者自己存進檔案的修改 / The changes that the user saved to the file.
    void ownChangesSaved(const QString& path, const QList<je::SavedText>& saves);
    void pathChanged(const QString& path);
    void languageChanged();
    void cursorMoved(int line, int column);
    /// 在行號區按右鍵 / The gutter was right-clicked on this line.
    void gutterMenuRequested(int line, const QPoint& globalPos);
    void annotationClicked(int line);
    /// 編碼或換行符號改了 / The encoding or line separator changed.
    void formatChanged();
    /// 診斷、搜尋結果或 Git 變更標記換了 / The diagnostics, search hits or Git change markers changed.
    void markersChanged();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool event(QEvent* event) override;
    void insertFromMimeData(const QMimeData* source) override;

private:
    friend class LargeFileEditor;
    LargeFileEditor* largeFile() const;
    void initialize();
    void syncViews();
    int bottomPanelHeight() const;
    int rightPanelWidth() const;
    enum class DiskRead { Loaded, Background, Failed };
    DiskRead readDiskText(const QString& path, QString* text, QString* error);
    void adoptLargeFile();
    void leaveLanguageFeatures();
    QString decode(QByteArray bytes);
    void rememberDiskState();
    void cleanUpBeforeSave();
    bool handleSpecialKey(QKeyEvent* event);
    bool handleAutoPair(const QString& text);
    void insertNewline();
    void indentSelection(int direction);
    bool smartBackspace();
    void smartHome(bool select);
    void setupSyntax();
    void updateLineNumberAreaWidth();
    void updateLineNumberArea(const QRect& rect, int dy);
    void refreshExtraSelections();
    /// 主題或配色換了：重設調色盤、語法格式與所有標示 / The theme or scheme changed: reset palette, syntax formats and marks.
    void applyTheme();
    void applyEditorFont();
    void updateBracketMatch();
    void paintLineChange(QPainter& painter, int blockNumber, int top, int bottom) const;
    QString commentPrefix() const;
    void toggleBlockComment(const QString& open, const QString& close);
    bool opensIndentedBlock(const QString& lineBefore) const;
    void paintFoldPlaceholders(QPainter& painter);
    void paintBreakpoint(QPainter& painter, int line, int top) const;
    int lineAtGutterY(int y) const;
    const Diagnostic* diagnosticAt(int position) const;

    QWidget* lineNumberArea_;
    DocumentMirror* mirror_;
    LargeFileEditor* largeFile_ = nullptr;
    QPointer<CodeEditor> primary_;
    QList<QPointer<CodeEditor>> views_;
    QList<ViewportPainter> underlays_;
    QList<ViewportPainter> overlays_;
    int runColumnWidth_ = 0;
    GutterClickHandler runColumnClick_;
    bool lineNumbersVisible_ = true;
    QPointer<QWidget> bottomPanel_;
    QPointer<QWidget> rightPanel_;
    SyntaxTree* syntaxTree_ = nullptr;
    SemanticHighlighter* highlighter_ = nullptr;
    QPointer<QCompleter> completer_;
    QString filePath_;
    QString languageId_;
    QString lineEnding_ = QStringLiteral("\n");
    bool indentOnPaste_ = true;
    QString encodingName_ = QStringLiteral("UTF-8");
    bool encodingChosen_ = false;
    QList<QTextEdit::ExtraSelection> highlightLayers_[static_cast<int>(HighlightLayer::Count)];
    QList<GutterPainter> gutterPainters_;
    QDateTime diskModified_;
    qint64 diskSize_ = -1;
    QByteArray diskDigest_;
    // 緩衝區裡還沒存檔、由代理改的部分 / What an agent changed in the buffer and is not saved yet.
    struct OthersChange {
        QString before;
        QString after;
    };
    QList<OthersChange> othersChanges_;
    std::optional<QString> othersFrom_;
    void forgetOthersChanges();
    void reportOwnChanges(const std::optional<QByteArray>& before, const QByteArray& after);
    // 上次讀寫時各行的雜湊：存檔時用來判斷哪些行改過 / Line hashes at the last read or write, telling changed lines apart on save.
    QSet<size_t> savedLineHashes_;
    bool cleanUpOnSave_ = true;
    int indentWidth_ = kIndentWidth;
    bool useTabs_ = false;
    EditorConfigRules editorConfig_;
    QString indentUnit() const;
    QList<Diagnostic> diagnostics_;
    QList<QTextEdit::ExtraSelection> diagnosticSelections_;
    QList<QTextEdit::ExtraSelection> searchSelections_;
    QList<QTextEdit::ExtraSelection> bracketSelections_;
    FoldingController* folding_ = nullptr;
    MultiCursor* multiCursor_ = nullptr;
    BreakpointStore* breakpoints_ = nullptr;
    QStringList annotations_;
    int annotationWidth_ = 0;
    int executionLine_ = -1;
    QList<LineChange> lineChanges_;
    // 每行的變更種類（0 無、1 新增、2 修改）與刪除標記所在的行，畫行號時直接查表
    // Each line's change kind (0 none, 1 added, 2 modified) and the lines carrying a deletion
    // marker, looked up directly while the gutter is painted.
    std::vector<std::uint8_t> lineMarks_;
    std::vector<int> deletionLines_;
};

}  // namespace je
