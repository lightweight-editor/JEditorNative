#pragma once

#include "core/BreakpointStore.h"

#include <QDialog>

class QLineEdit;

namespace je {

/// 編輯一個中斷點的條件、命中次數與記錄訊息，像 PyCharm 在中斷點上按右鍵出現的視窗。
/// Edit a breakpoint's condition, hit count and log message, like the window PyCharm shows when a
/// breakpoint is right-clicked.
class BreakpointDialog : public QDialog {
    Q_OBJECT

public:
    /// 函式中斷點沒有記錄訊息 / A function breakpoint has no log message.
    enum class Kind { Line, Function };
    BreakpointDialog(const QString& location, const BreakpointOptions& options, QWidget* parent = nullptr, Kind kind = Kind::Line);
    BreakpointOptions options() const;

private:
    // 對話框只編輯文字欄位；啟用與暫時旗標原樣帶回，編輯停用的中斷點不會把它重新啟用。
    // The dialog edits only the text fields; enabled and temporary are carried through, so editing a
    // disabled breakpoint does not re-enable it.
    BreakpointOptions original_;
    QLineEdit* condition_;
    QLineEdit* hitCondition_;
    QLineEdit* logMessage_;
};

}  // namespace je
