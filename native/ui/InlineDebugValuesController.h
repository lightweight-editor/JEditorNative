#pragma once

#include "core/InlineDebugValues.h"
#include "ui/DebugSession.h"

#include <QMap>
#include <QMetaObject>
#include <QObject>
#include <QPointer>

#include <functional>

class QPainter;
class QTextDocument;

namespace je {

class CodeEditor;
class DebugPanel;

/// 暫停時在編輯器行尾畫出區域變數的值（PyCharm 的 Show Values Inline）。值來自除錯面板已經載入的
/// Locals 範圍，不另外求值；只畫不插入文字，所以不能編輯、也不會被選取或複製。繼續、停止或改了文字就清掉。
/// Paints the locals' values after the line ends while paused (PyCharm's Show Values Inline). The
/// values are the Locals scope the debug panel already loaded, with no extra evaluation; they are
/// painted, never inserted, so they cannot be edited, selected or copied. Resuming, stopping or an edit
/// clears them.
class InlineDebugValuesController : public QObject {
    Q_OBJECT

public:
    using EditorList = std::function<QList<CodeEditor*>()>;

    InlineDebugValuesController(DebugSession* session, DebugPanel* panel, EditorList editors, QObject* parent = nullptr);

    /// 某一行目前顯示的文字（測試用）/ The text a line shows now, for tests.
    QString lineText(int line) const;

private:
    void onLocals(const QList<DebugVariable>& variables);
    void onStateChanged(DebugSession::State state);
    void render();
    void clear();
    CodeEditor* editorFor(const QString& path) const;
    QList<CodeEditor*> viewsOf(const QTextDocument* document) const;
    void installPainter(CodeEditor* view);
    void paint(QPainter& painter, CodeEditor* view) const;

    DebugSession* session_;
    DebugPanel* panel_;
    EditorList editors_;
    inline_debug::InlineValueHistory history_;
    QList<DebugVariable> locals_;
    QPointer<QTextDocument> document_;
    QMetaObject::Connection editConnection_;
    QMap<int, QList<inline_debug::InlineValue>> lines_;
};

}  // namespace je
