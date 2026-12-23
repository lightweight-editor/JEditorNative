#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>

namespace je {

class CodeEditor;
class EditorLsp;

/// 向語言伺服器要語意標記，交給編輯器的上色器。輸入停下來才要；大檔案只要看得到的那幾行。
/// Asks the language server for semantic tokens and hands them to the editor's highlighter, once typing pauses. A large file
/// asks for the visible lines only.
class SemanticColors : public QObject {
    Q_OBJECT

public:
    SemanticColors(CodeEditor* editor, EditorLsp* lsp);

    void setEnabled(bool enabled);
    /// 超過這麼多行就只要看得到的部分（測試可調整）/ Above this many lines only the visible part is requested; tests change it.
    void setFullDocumentLines(int lines) { fullDocumentLines_ = lines; }

private:
    void requestNow();

    CodeEditor* editor_;
    QPointer<EditorLsp> lsp_;
    QTimer timer_;
    int fullDocumentLines_;
    bool enabled_ = true;
};

}  // namespace je
