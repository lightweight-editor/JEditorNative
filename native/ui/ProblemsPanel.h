#pragma once

#include "core/CodeInspection.h"

#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class LspManager;
struct ProblemList;

/// 列出問題，依檔案分組；範圍可選「專案」（語言伺服器回報的全部）、「目前檔案」或「檢查結果」（Inspect Code）。
/// Problems grouped by file; the scope is the project (everything the language servers report), the
/// current file, or the results of Inspect Code.
class ProblemsPanel : public QWidget {
    Q_OBJECT

public:
    ProblemsPanel(LspManager* manager, QWidget* parent = nullptr);

    /// 重新整理；連續的變動會合併成一次 / Refresh; a burst of changes is merged into one refresh.
    void scheduleRefresh();

    void setCurrentFile(const QString& path);
    /// 顯示 Inspect Code 的結果並切換到那個範圍 / Show Inspect Code's results and switch to that scope.
    void setInspectionResults(const ProblemsByFile& problems, const QStringList& notes = {});
    void setInspectionRunning(bool running);
    void resetInspection();

signals:
    void locationActivated(const QString& path, int line, int column);
    void countsChanged(int errors, int warnings);
    void inspectRequested();
    void stopInspectionRequested();
    /// 把問題交給代理 / Hand problems to an agent.
    void sendRequested(const QString& text);
    void notebookLocationActivated(const QString& path, int cell, int line, int column);

private:
    void refresh();
    void displayBatch(const std::shared_ptr<ProblemList>& view, quint64 generation);
    ProblemsByFile problemsInScope() const;
    void onItemActivated(QTreeWidgetItem* item);
    void showMenu(const QPoint& position);
    void send(const ProblemsByFile& problems);

    LspManager* manager_;
    QTreeWidget* tree_;
    QComboBox* scope_;
    QToolButton* inspect_;
    QToolButton* wholeProject_;
    QToolButton* send_;
    QLabel* notes_;
    quint64 generation_ = 0;
    QString currentFile_;
    ProblemsByFile inspection_;
    bool refreshScheduled_ = false;
};

}  // namespace je
