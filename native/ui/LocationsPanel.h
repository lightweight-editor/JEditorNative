#pragma once

#include "core/UsageSearch.h"

#include <QHash>
#include <QSet>
#include <QWidget>

class QAction;
class QHBoxLayout;
class QLabel;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

/// 依檔案分組的位置清單。只有找使用處時才建立篩選與分組選單。
/// Locations grouped by file. Only the Usages view creates filter and grouping menus.
class LocationsPanel : public QWidget {
    Q_OBJECT

public:
    explicit LocationsPanel(QWidget* parent = nullptr);

    void setLocations(const QString& title, const QList<LocationItem>& items, const QString& root);
    void enableUsageTools();
    void clear();

signals:
    void locationActivated(const QString& path, int line, int column);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void rerender();
    void renderBatch();
    QTreeWidgetItem* groupFor(const LocationItem& item);
    bool visible(UsageKind kind) const;
    void setExcluded(QTreeWidgetItem* item, bool excluded);
    void onItemActivated(QTreeWidgetItem* item);

    QHBoxLayout* header_;
    QLabel* title_;
    QTreeWidget* tree_;
    QTimer* render_;
    QList<LocationItem> pending_;
    qsizetype next_ = 0;
    QString root_;
    QString caption_;
    int shown_ = 0;
    QHash<QString, QTreeWidgetItem*> groups_;
    QHash<int, QAction*> shortcuts_;
    QSet<int> excluded_;
    bool imports_ = true;
    bool reads_ = true;
    bool writes_ = true;
    bool directories_ = false;
    bool structure_ = false;
    bool modules_ = false;
    bool flatten_ = false;
    bool types_ = false;
};

}  // namespace je
