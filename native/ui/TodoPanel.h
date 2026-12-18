#pragma once

#include "core/TextSearch.h"

#include <QWidget>

class QComboBox;
class QLabel;

namespace je {

class FileIndex;
class LocationsPanel;

/// TODO 工具視窗：在背景執行緒找專案註解裡的 TODO 字詞（預設 TODO 與 FIXME，可自訂），依檔案分組。
/// 只在打開或按重新整理時搜尋。
/// The TODO tool window: finds the TODO words (TODO and FIXME by default, user-defined) in the project's
/// comments on a worker thread, grouped by file. It searches only when opened or refreshed.
class TodoPanel : public QWidget {
    Q_OBJECT

public:
    TodoPanel(FileIndex* index, QWidget* parent = nullptr);

    /// 檔案有變動：下次打開時重新搜尋 / Files changed: search again the next time the panel opens.
    void markStale();
    void refresh();
    /// 編輯 TODO 字詞的小對話框；按確定就存進設定並重新搜尋 / The small dialog that edits the TODO words;
    /// OK stores them in the settings and searches again.
    void editPatterns();

signals:
    void locationActivated(const QString& path, int line, int column);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void showHits(const QList<SearchHit>& hits, bool truncated);

    FileIndex* index_;
    ProjectSearch* search_;
    LocationsPanel* results_;
    QLabel* summary_;
    QComboBox* scope_;
    bool stale_ = true;
};

}  // namespace je
