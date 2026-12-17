#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

#include <functional>

class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

/// 階層裡的一個節點：名稱、說明、位置，以及伺服器原本給的項目（展開時要送回去）。
/// One node of a hierarchy: name, detail, location and the server's own item (sent back on expand).
struct HierarchyNode {
    QString name;
    QString detail;
    QString path;
    int line = 0;
    int column = 0;
    QJsonObject item;
};

/// 呼叫階層與型別階層（Ctrl+Alt+H、Ctrl+H）的工具視窗：子節點在展開時才向伺服器要。
/// The Call Hierarchy and Type Hierarchy tool window (Ctrl+Alt+H, Ctrl+H): children are asked from
/// the server only when a node is expanded.
class HierarchyPanel : public QWidget {
    Q_OBJECT

public:
    /// 要某個節點的子節點；reverse 表示另一個方向（呼叫者／被呼叫者、父型別／子型別）。
    /// Ask for a node's children; reverse is the other direction (callers / callees, supertypes / subtypes).
    using Fetch = std::function<void(const QJsonObject& item, bool reverse, std::function<void(QList<HierarchyNode>)>)>;

    explicit HierarchyPanel(QWidget* parent = nullptr);

    void showRoot(const QString& title, const QString& forwardLabel, const QString& reverseLabel, const HierarchyNode& root,
                  Fetch fetch);

signals:
    void locationActivated(const QString& path, int line, int column);

private:
    QTreeWidgetItem* addNode(QTreeWidgetItem* parent, const HierarchyNode& node);
    void expandNode(QTreeWidgetItem* item);
    void rebuild();

    QLabel* title_;
    QToolButton* direction_;
    QTreeWidget* tree_;
    HierarchyNode root_;
    Fetch fetch_;
    bool reverse_ = false;
    int generation_ = 0;
    QString forwardLabel_;
    QString reverseLabel_;
};

}  // namespace je
