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
    BreakpointDialog(const QString& location, const BreakpointOptions& options, QWidget* parent = nullptr);
    BreakpointOptions options() const;

private:
    QLineEdit* condition_;
    QLineEdit* hitCondition_;
    QLineEdit* logMessage_;
};

}  // namespace je
