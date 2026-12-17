#pragma once

#include "core/Coverage.h"

#include <QWidget>

class QLabel;
class QTreeWidget;

namespace je {

/// PyCharm 的 Coverage 工具視窗：依資料夾與檔案列出語句與分支覆蓋率，雙擊開檔。
/// PyCharm's Coverage tool window: statement and branch coverage by folder and file; double-click opens.
class CoveragePanel : public QWidget {
    Q_OBJECT

public:
    explicit CoveragePanel(QWidget* parent = nullptr);

    void setReport(const CoverageReport& report, const QString& root, const QString& title);
    void clear();

signals:
    void fileActivated(const QString& path);

private:
    QLabel* summary_;
    QTreeWidget* tree_;
    QString root_;
};

}  // namespace je
