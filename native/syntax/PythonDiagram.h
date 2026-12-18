#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>

namespace je {

/// 類別圖裡的一個方塊。file 空白表示專案外（或範圍外）的基底類別，只顯示名稱。
/// One box of a class diagram. An empty file marks a base class outside the project or scope, shown by name only.
struct DiagramClass {
    QString name;
    QString file;
    int line = 0;
    int column = 0;
    QStringList fields;
    QStringList methods;
    /// 原文寫的基底類別，例如 "models.Model" / The bases as written, such as "models.Model".
    QStringList bases;
};

struct ClassDiagram {
    QList<DiagramClass> classes;
    /// 子類別 → 父類別的索引 / Child index → parent index.
    QList<std::pair<int, int>> edges;
    /// 類別或檔案數超過上限 / The class or file limit was reached.
    bool limited = false;
};

/// 只讀原始碼。基底類別依最後一段名稱比對，同名時優先同一檔案；找不到的成為外部方塊。
/// Source only. Bases match by their last dotted name, preferring the same file; unmatched ones become external boxes.
ClassDiagram pythonClassDiagram(const QStringList& files, const QHash<QString, QString>& buffers,
                                const std::atomic_bool& cancel);

/// 分層：父類別在子類別上一層以上；每一層內依父類別的平均位置排序以減少交叉。回傳每層的類別索引。
/// Layering: a parent sits at least one layer above its children, and each layer is ordered by the mean
/// position of its parents to reduce crossings. Returns the class indexes of each layer.
QList<QList<int>> diagramLayers(const ClassDiagram& diagram);

}  // namespace je
