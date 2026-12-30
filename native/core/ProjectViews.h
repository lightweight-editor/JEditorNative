#pragma once

#include "core/PythonProject.h"

#include <QRectF>

#include <atomic>
#include <optional>

namespace je {

enum class DiagramKind { Classes, Modules };

struct DiagramRequest {
    DiagramKind kind = DiagramKind::Classes;
    QString query;
    int focus = -1;   // 篩選直接鄰居 / Restrict the graph to direct neighbours.
    int anchor = -1;  // 選取的項目優先顯示 / Prefer this node when space is limited.
    bool members = true;
};

struct DiagramCard {
    static constexpr int kHeader = 48;
    static constexpr int kRow = 20;
    int entity;
    QRectF rect;
    QList<int> rows;
    int omitted = 0;
};

struct DiagramLink {
    int from;  // 圖內的卡片索引 / Index into the visible cards.
    int to;
    NavigationPoint point;
    bool cycle = false;
    QList<QPointF> points;
};

struct ProjectDiagram {
    QList<int> matches;
    QList<DiagramCard> cards;
    QList<DiagramLink> links;
    QSizeF size;
    bool limited = false;
    bool cancelled = false;
};

/// 搜尋、排名與連線配置在工作執行緒進行。完整符合清單和有限的可見卡片分開保存。
/// Search, rank and route edges on a worker. Retain every match but only a bounded set of cards.
ProjectDiagram buildProjectDiagram(const PythonProject& project, const DiagramRequest& request,
                                   const std::atomic_bool& cancel);

struct EndpointFilter {
    enum Column { Method, Pattern, Handler, Framework, Source, ColumnCount };
    QString query;
    std::optional<PythonRoute::Framework> framework;
    Column sort = Pattern;
    Qt::SortOrder order = Qt::AscendingOrder;
};

QString frameworkName(PythonRoute::Framework framework);
QList<int> matchingEndpoints(const PythonProject& project, const EndpointFilter& filter,
                             const std::atomic_bool& cancel);

}  // namespace je
