#pragma once

#include "core/LspTypes.h"

#include <QList>
#include <QPlainTextEdit>
#include <QPointer>
#include <QStringConverter>
#include <QTextEdit>

class QCompleter;

namespace je {

class BreakpointStore;
class DocumentMirror;
class SyntaxTree;
class TreeSitterHighlighter;

/// 程式碼編輯器：行號、縮排、括號配對、註解切換、診斷底線，以及 Tree-sitter 上色。
/// The code editor: line numbers, indentation, bracket matching, comment toggling, diagnostic
/// underlines and Tree-sitter highlighting. Language-server features live in EditorLsp.
class CodeEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    static constexpr int kIndentWidth = 4;

    explicit CodeEditor(QWidget* parent = nullptr);
    ~CodeEditor() override;

    /// 讀入檔案（UTF-8，不合法時改用系統編碼），保留換行與 BOM 以便原樣存回。
    /// Load a file (UTF-8, or the system encoding when it is not valid UTF-8), remembering its line
    /// endings and BOM so it is saved back the same way.
    bool loadFile(const QString& path, QString* error);
    bool save(QString* error);
    bool saveAs(const QString& path, QString* error);

    /// 設定語言（決定上色、註解符號與縮排規則），用於沒有檔名的文件。
    /// Set the language (highlighting, comment marker, indentation rules) of a document without a file name.
    void setLanguage(const QString& languageId);

    QString filePath() const { return filePath_; }
    QString languageId() const { return languageId_; }
    QString displayName() const;
    DocumentMirror* mirror() const { return mirror_; }
    /// 文件目前的文字（換行為 \n，不經 toPlainText 的轉換）/ The current text, unconverted.
    const QString& currentText() const;

    void setDiagnostics(const QList<Diagnostic>& diagnostics);
    const QList<Diagnostic>& diagnostics() const { return diagnostics_; }
    void setSearchMatches(const QList<QTextCursor>& matches);

    /// LSP 位置與文件位置互轉 / Convert between LSP positions and document positions.
    int positionAt(const LspPosition& position) const;
    LspPosition lspPosition(int position) const;
    void goTo(const LspPosition& position);

    /// 游標前面那個識別字的起點 / Where the identifier before the cursor starts.
    int identifierStart(int position) const;
    QString wordAt(const QTextCursor& cursor) const;

    /// 以一個復原步驟套用一組編輯 / Apply a set of edits as one undo step.
    void applyTextEdits(QList<LspTextEdit> edits);
    /// 換掉全部文字但保留復原紀錄與游標所在行 / Replace the whole text, keeping undo and the cursor's line.
    void replaceAllText(const QString& text);

    void setCompleter(QCompleter* completer);

    void toggleComment();
    void duplicateLine();
    void deleteLines();
    void moveLines(int direction);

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

signals:
    /// 使用者打了字（退格鍵為 "\b"）/ The user typed text ("\b" for backspace).
    void typed(const QString& text);
    void completionShortcut();
    void hoverRequested(int position, const QPoint& globalPos);
    void definitionRequested(int position);
    void saved(const QString& path);
    void cursorMoved(int line, int column);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    bool viewportEvent(QEvent* event) override;

private:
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
    void updateBracketMatch();
    QString commentPrefix() const;
    const Diagnostic* diagnosticAt(int position) const;

    QWidget* lineNumberArea_;
    DocumentMirror* mirror_;
    SyntaxTree* syntaxTree_ = nullptr;
    TreeSitterHighlighter* highlighter_ = nullptr;
    QPointer<QCompleter> completer_;
    QString filePath_;
    QString languageId_;
    QString lineEnding_ = QStringLiteral("\n");
    bool hasBom_ = false;
    QStringConverter::Encoding encoding_ = QStringConverter::Utf8;
    QList<Diagnostic> diagnostics_;
    QList<QTextEdit::ExtraSelection> diagnosticSelections_;
    QList<QTextEdit::ExtraSelection> searchSelections_;
    QList<QTextEdit::ExtraSelection> bracketSelections_;
    BreakpointStore* breakpoints_ = nullptr;
    int executionLine_ = -1;
};

}  // namespace je
