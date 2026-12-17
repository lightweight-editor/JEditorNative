#pragma once

#include <QString>
#include <QWidget>

class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class LspManager;

/// 列出語言伺服器回報的所有問題，依檔案分組 / Every problem the language servers report, grouped by file.
class ProblemsPanel : public QWidget {
    Q_OBJECT

public:
    ProblemsPanel(LspManager* manager, QWidget* parent = nullptr);

    /// 重新整理；連續的變動會合併成一次 / Refresh; a burst of changes is merged into one refresh.
    void scheduleRefresh();

signals:
    void locationActivated(const QString& path, int line, int column);
    void countsChanged(int errors, int warnings);

private:
    void refresh();
    void onItemActivated(QTreeWidgetItem* item);

    LspManager* manager_;
    QTreeWidget* tree_;
    bool refreshScheduled_ = false;
};

}  // namespace je
