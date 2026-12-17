#pragma once

#include "core/GitParse.h"
#include "core/LspTypes.h"

#include <QList>
#include <QPlainTextEdit>
#include <QPointer>
#include <QStringConverter>
#include <QTextEdit>

#include <cstdint>
#include <vector>

class QCompleter;
class QPainter;

namespace je {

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
    /// 換掉全部文字但保留復原紀錄與游標所在行 / Replace the whole text, keeping undo and the cursor's line.
    void replaceAllText(const QString& text);

    void setCompleter(QCompleter* completer);

    void toggleComment();
    void duplicateLine();
    void deleteLines();
    void moveLines(int direction);

    int lineNumberAreaWidth() const;
    void paintLineNumbers(QPaintEvent* event);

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
    void paintLineChange(QPainter& painter, int blockNumber, int top, int bottom) const;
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
    QList<LineChange> lineChanges_;
    // 每行的變更種類（0 無、1 新增、2 修改）與刪除標記所在的行，畫行號時直接查表
    // Each line's change kind (0 none, 1 added, 2 modified) and the lines carrying a deletion
    // marker, looked up directly while the gutter is painted.
    std::vector<std::uint8_t> lineMarks_;
    std::vector<int> deletionLines_;
};

}  // namespace je
