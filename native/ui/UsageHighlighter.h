#pragma once

#include <QObject>

class QTimer;

namespace je {

class CodeEditor;
class EditorLsp;

/// PyCharm 的「標示使用處」：游標停在識別字上一會兒，就把同一個識別字都標出來。
/// 有語言伺服器時用 documentHighlight，否則只在看得到的範圍找同名的整個字。
/// PyCharm's usage highlighting: when the caret rests on an identifier, every use of it is marked —
/// through documentHighlight when a server offers it, otherwise by whole-word matches in the
/// visible part only.
class UsageHighlighter : public QObject {
    Q_OBJECT

public:
    static constexpr int kDelayMs = 300;

    UsageHighlighter(CodeEditor* editor, EditorLsp* lsp);

private:
    void schedule();
    void update();
    void highlightLocally(const QString& word);
    void show(const QList<std::pair<int, int>>& ranges);

    CodeEditor* editor_;
    EditorLsp* lsp_;
    QTimer* timer_;
    int revision_ = 0;
};

}  // namespace je
