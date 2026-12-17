#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

/// 一個位置（行、欄從 0 起算）與它那一行的內容 / A location (0-based line and column) and the text of its line.
struct LocationItem {
    QString path;
    int line = 0;
    int column = 0;
    int length = 0;
    QString preview;
};

/// 依檔案分組的位置清單，用於搜尋結果與找使用處。
/// A list of locations grouped by file, used for search results and usages.
class LocationsPanel : public QWidget {
    Q_OBJECT

public:
    explicit LocationsPanel(QWidget* parent = nullptr);

    /// 顯示一組位置；路徑以 root 底下的相對路徑顯示 / Show locations, with paths shown relative to root.
    void setLocations(const QString& title, const QList<LocationItem>& items, const QString& root);
    void clear();

signals:
    void locationActivated(const QString& path, int line, int column);

private:
    void renderBatch();
    void onItemActivated(QTreeWidgetItem* item);

    QLabel* title_;
    QTreeWidget* tree_;
    QTimer* render_;
    QList<LocationItem> pending_;
    qsizetype next_ = 0;
    QString root_;
    QHash<QString, QTreeWidgetItem*> files_;
};

}  // namespace je
