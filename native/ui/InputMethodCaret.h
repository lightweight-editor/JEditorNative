#pragma once

#include <QObject>

class QApplication;

namespace je {

/// 讓每個輸入框在使用輸入法（注音、拼音）時都看得到游標。整個程式裝一次。
/// Keeps the caret visible in every text field while an input method (Zhuyin, Pinyin) is used. Installed once per program.
class InputMethodCaret final : public QObject {
public:
    explicit InputMethodCaret(QApplication& app);

    bool eventFilter(QObject* watched, QEvent* event) override;
};

}  // namespace je
