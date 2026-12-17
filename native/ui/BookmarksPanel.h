#pragma once

#include "core/NavigationHistory.h"

#include <QChar>
#include <QHash>
#include <QWidget>

#include <atomic>
#include <memory>

class QTreeView;

namespace je {

class BreakpointStore;
class BookmarkModel;

/// Bookmarks 工具視窗（Alt+2）：列出專案的書籤與它們的記號，雙擊跳過去。
/// The Bookmarks tool window (Alt+2): the project's bookmarks with their mnemonics; double-click jumps.
class BookmarksPanel : public QWidget {
    Q_OBJECT

public:
    explicit BookmarksPanel(QWidget* parent = nullptr);

    ~BookmarksPanel() override;
    void refresh(const BreakpointStore* bookmarks, const QHash<QChar, NavigationPoint>& mnemonics,
                 const QHash<QString, QString>& buffers = {});

signals:
    void locationActivated(const QString& path, int line);

private:
    QTreeView* tree_;
    BookmarkModel* model_;
    std::shared_ptr<std::atomic_bool> cancel_;
};

}  // namespace je
