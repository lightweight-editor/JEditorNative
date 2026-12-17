#pragma once

#include "core/NavigationHistory.h"

#include <QChar>
#include <QHash>
#include <QWidget>

class QTreeWidget;

namespace je {

class BreakpointStore;

/// Bookmarks 工具視窗（Alt+2）：列出專案的書籤與它們的記號，雙擊跳過去。
/// The Bookmarks tool window (Alt+2): the project's bookmarks with their mnemonics; double-click jumps.
class BookmarksPanel : public QWidget {
    Q_OBJECT

public:
    explicit BookmarksPanel(QWidget* parent = nullptr);

    void refresh(const BreakpointStore* bookmarks, const QHash<QChar, NavigationPoint>& mnemonics);

signals:
    void locationActivated(const QString& path, int line);

private:
    QTreeWidget* tree_;
};

}  // namespace je
