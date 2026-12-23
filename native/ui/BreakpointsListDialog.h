#pragma once

#include <QDialog>

class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class BreakpointStore;

/// PyCharm 的 View Breakpoints（Ctrl+Shift+F8）：列出所有中斷點，可停用、編輯條件、刪除或跳過去。
/// PyCharm's View Breakpoints (Ctrl+Shift+F8): every breakpoint, to disable, edit, remove or jump to.
class BreakpointsListDialog : public QDialog {
    Q_OBJECT

public:
    BreakpointsListDialog(BreakpointStore* store, QWidget* parent = nullptr);

signals:
    void locationActivated(const QString& path, int line);

private:
    void populate();
    void editCurrent();
    void removeCurrent();
    void addFunction();

    BreakpointStore* store_;
    QTreeWidget* tree_;
    bool updating_ = false;
};

}  // namespace je
