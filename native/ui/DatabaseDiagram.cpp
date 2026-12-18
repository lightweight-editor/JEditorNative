#include "ui/DatabaseDiagram.h"

#include <QHash>

namespace je {

namespace {

enum SchemaColumn { kTable, kColumn, kType, kPrimaryKey, kTargetTable, kTargetColumn, kSchemaColumns };
// 方塊用來表示「這是資料庫表格」的標記；不是檔案路徑，雙擊不會開啟任何東西
// Marks a box as a database table. It is not a file path, so a double-click opens nothing.
constexpr char kTableMarker[] = "database-table";

int boxFor(ClassDiagram& diagram, QHash<QString, int>& boxes, const QString& table, bool external) {
    if (const auto it = boxes.constFind(table); it != boxes.cend()) {
        return *it;
    }
    DiagramClass box;
    box.name = table;
    box.file = external ? QString() : QString::fromLatin1(kTableMarker);
    diagram.classes.append(box);
    const int id = static_cast<int>(diagram.classes.size() - 1);
    boxes.insert(table, id);
    return id;
}

}  // namespace

ClassDiagram databaseDiagram(const DatabaseResult& schema) {
    ClassDiagram diagram;
    diagram.kind = ClassDiagram::Kind::Modules;
    diagram.limited = schema.truncated;
    QHash<QString, int> boxes;
    for (const QStringList& row : schema.rows) {
        if (row.size() >= kSchemaColumns && !row.at(kTable).isEmpty()) {
            boxFor(diagram, boxes, row.at(kTable), false);
        }
    }
    for (const QStringList& row : schema.rows) {
        if (row.size() < kSchemaColumns || row.at(kTable).isEmpty()) {
            continue;
        }
        const int id = boxes.value(row.at(kTable));
        const bool primary = !row.at(kPrimaryKey).isEmpty() && row.at(kPrimaryKey) != QLatin1String("0");
        const QString field = QStringLiteral("%1: %2%3").arg(row.at(kColumn), row.at(kType), primary ? QStringLiteral(" (PK)") : QString());
        if (!diagram.classes[id].fields.contains(field)) {
            diagram.classes[id].fields.append(field);
        }
        const QString target = row.at(kTargetTable);
        if (target.isEmpty()) {
            continue;
        }
        const QString targetColumn = row.at(kTargetColumn).isEmpty() ? QStringLiteral("…") : row.at(kTargetColumn);
        diagram.classes[id].methods.append(QStringLiteral("%1 → %2.%3").arg(row.at(kColumn), target, targetColumn));
        const int parent = boxFor(diagram, boxes, target, true);
        if (parent != id && !diagram.edges.contains(std::pair{id, parent})) {
            diagram.edges.append({id, parent});
        }
    }
    return diagram;
}

}  // namespace je
