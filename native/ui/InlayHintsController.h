#pragma once

#include "core/InlayHints.h"

#include <QHash>
#include <QObject>
#include <QPointer>

class QFont;
class QPainter;
class QTimer;

namespace je {

class CodeEditor;
class EditorLsp;

/// 語言伺服器的嵌入提示（變數型別、回傳型別、參數名稱）。只要求看得到的那幾行，捲動或編輯停下來才要求；
/// 提示畫在行尾，不插入文字，所以游標位置與複製的內容都不受影響。
/// The language server's inlay hints (variable and return types, parameter names). Only the visible
/// lines are requested, once scrolling or typing pauses; hints are painted at the end of the line and
/// never inserted, so caret positions and copied text are untouched.
class InlayHintsController : public QObject {
    Q_OBJECT

public:
    InlayHintsController(CodeEditor* editor, EditorLsp* lsp);

    void setOptions(bool enabled, bool types, bool parameters);
    void paint(QPainter& painter) const;
    /// 某一行目前顯示的提示文字（測試用）/ The hint text a line shows now, for tests.
    QString lineText(int line) const { return lineTexts_.value(line); }
    /// 這一行的提示在文字後面佔了多寬（沒有提示時為 0），行內除錯值接在它後面畫。
    /// How far this line's hint reaches past the text (0 without one); inline debugger values follow it.
    int lineEndWidth(int line) const;
    /// 行尾提示用的字型：比編輯器小一級的斜體 / The font of end-of-line hints: italic, one step smaller.
    static QFont hintFont(const QFont& editorFont);
    void requestNow();

private:
    void scheduleRequest();
    void onHints(const QList<InlayHint>& hints);

    CodeEditor* editor_;
    QPointer<EditorLsp> lsp_;
    QTimer* timer_;
    QList<InlayHint> hints_;
    QHash<int, QString> lineTexts_;
    bool enabled_ = true;
    bool types_ = true;
    bool parameters_ = false;
    int generation_ = 0;
};

}  // namespace je
