#pragma once

#include "core/TextSearch.h"

#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;

namespace je {

class FileIndex;
class LocationsPanel;

/// 在整個專案中尋找文字（Ctrl+Shift+F），在背景執行緒搜尋。
/// Find in files (Ctrl+Shift+F), searched on a worker thread.
class SearchPanel : public QWidget {
    Q_OBJECT

public:
    SearchPanel(FileIndex* index, QWidget* parent = nullptr);

    /// 帶入要找的文字並把焦點放到輸入框 / Fill in the text to find and focus the input.
    void focusSearch(const QString& text);

signals:
    void locationActivated(const QString& path, int line, int column);

private:
    void startSearch();
    void onFinished(const QList<SearchHit>& hits, bool truncated);

    FileIndex* index_;
    ProjectSearch* search_;
    QLineEdit* input_;
    QCheckBox* caseSensitive_;
    QCheckBox* wholeWord_;
    QCheckBox* regex_;
    QLabel* status_;
    LocationsPanel* results_;
    bool waitingForIndex_ = false;
};

}  // namespace je
