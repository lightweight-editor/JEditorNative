#pragma once

#include "syntax/PythonEndpoints.h"

#include <QWidget>

#include <functional>
#include <memory>

class QLabel;
class QLineEdit;
class QTreeWidget;

namespace je {

class CodeEditor;
class FileIndex;

/// Endpoints 工具視窗：在工作執行緒找出專案中 Flask、FastAPI 與 Django 的 HTTP 路由。
/// 只在打開或按重新整理時掃描；雙擊或 Enter 跳到處理函式。
/// The Endpoints tool window: finds the project's Flask, FastAPI and Django HTTP routes on a worker.
/// It scans only when opened or refreshed. Double-click or Enter opens the handler.
class EndpointsPanel : public QWidget {
    Q_OBJECT

public:
    EndpointsPanel(FileIndex* index, std::function<QList<CodeEditor*>()> editors, QWidget* parent = nullptr);
    ~EndpointsPanel() override;

    /// 檔案有變動：看得見就立刻重掃，否則等下次打開 / Files changed: rescan now if visible, otherwise on the next show.
    void markStale();
    void refresh();

signals:
    void locationActivated(const QString& path, int line, int column);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void cancel();
    void display(const EndpointScan& scan);
    void applyFilter();

    FileIndex* index_;
    std::function<QList<CodeEditor*>()> editors_;
    QLineEdit* filter_;
    QLabel* summary_;
    QTreeWidget* list_;
    std::shared_ptr<std::atomic_bool> cancel_;
    bool stale_ = true;
};

}  // namespace je
