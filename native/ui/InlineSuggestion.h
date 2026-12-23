#pragma once

#include <QObject>
#include <QString>
#include <QTextCursor>

class QKeyEvent;
class QTextBlock;

namespace je {

class CodeEditor;

/// 游標處的灰字建議（PyCharm 的 inline completion）。它畫在 Qt 給輸入法用的 preedit 區域，所以後面的文字會讓位、多行也撐得開，
/// 但文件內容、復原紀錄與存檔都不受影響。Tab 全部接受，Ctrl+Right 接受一個詞，Esc 取消；照著打字時建議跟著縮短。
/// A grey suggestion at the caret (PyCharm's inline completion). It uses the preedit area that Qt keeps for input
/// methods: the text after it makes room and several lines fit, while the document, its undo history and what is saved
/// stay as they are. Tab accepts all of it, Ctrl+Right one word and Esc none; typing the same text shortens it.
class InlineSuggestion final : public QObject {
    Q_OBJECT

public:
    /// 在游標處顯示。等待期間文字或游標改了就不顯示，回傳假。
    /// Show at the caret. Returns false, showing nothing, when the text or the caret changed while waiting.
    static bool offer(CodeEditor* editor, int revision, int position, const QString& code);
    static InlineSuggestion* of(CodeEditor* editor);

    void show(const QString& code);
    QString text() const { return code_; }
    void accept();
    void acceptWord();
    void dismiss();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    explicit InlineSuggestion(CodeEditor* editor);
    bool handleKey(const QKeyEvent* event);
    void onTextChanged(int position, const QString& removed, const QString& inserted);
    void paintInto(const QTextBlock& block, int position);
    void eraseFrom(const QTextBlock& block);

    CodeEditor* editor_;
    QString code_;
    /// 目前畫在版面裡的文字 / The text now in the block's layout.
    QString shown_;
    QTextCursor anchor_;
};

}  // namespace je
