#pragma once

#include "core/LspFeatures.h"

#include <QFrame>

class QLabel;
class QPlainTextEdit;

namespace je {

/// 參數提示（PyCharm 的 Parameter Info）：游標上方的小視窗，目前的參數以粗體標出。
/// Parameter info, as in PyCharm: a small window above the caret with the active parameter in bold.
class SignatureHelpPopup : public QFrame {
    Q_OBJECT

public:
    explicit SignatureHelpPopup(QPlainTextEdit* editor);

    /// 顯示說明；結果為空時關閉 / Show the help, or close when the result is empty.
    void showHelp(const SignatureHelpResult& help);

    /// 簽名文字轉成 HTML，作用中的參數加粗（公開以便測試）/ The signature as HTML, active parameter bold (public for tests).
    static QString formatSignature(const SignatureInfo& signature);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void placeAtCaret();

    QPlainTextEdit* editor_;
    QLabel* label_;
};

}  // namespace je
