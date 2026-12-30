#include "core/ProjectViews.h"

#include <QHash>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>

namespace je {
namespace {

constexpr int kMaxCards = 64;
constexpr int kMaxLinks = 192;
constexpr int kMaxRows = 5;
constexpr int kWidth = 208;
constexpr int kColumnGap = 76;
constexpr int kRowGap = 24;
constexpr int kMargin = 40;
constexpr int kInset = 6;
constexpr int kLaneGap = 5;
constexpr int kLaneCount = 4;

bool contains(const PythonEntity& entity, const QString& query) {
    if (query.isEmpty() || entity.name.contains(query, Qt::CaseInsensitive)) {
        return true;
    }
    return std::any_of(entity.members.begin(), entity.members.end(), [&](const PythonMember& row) {
        return row.name.contains(query, Qt::CaseInsensitive);
    });
}

QSet<int> neighbours(const QList<PythonEntity>& entities, int focus) {
    QSet<int> ids{focus};
    for (int i = 0; i < entities.size(); ++i) {
        for (const auto& edge : entities.at(i).dependencies) {
            if (edge.target == focus) {
                ids.insert(i);
            } else if (i == focus) {
                ids.insert(edge.target);
            }
        }
    }
    return ids;
}

DiagramCard makeCard(int id, const PythonEntity& entity, const QString& query, bool members) {
    DiagramCard card{id, {}, {}, 0};
    if (members && !query.isEmpty()) {
        for (int i = 0; i < entity.members.size() && card.rows.size() < kMaxRows; ++i) {
            if (entity.members.at(i).name.contains(query, Qt::CaseInsensitive)) {
                card.rows.append(i);
            }
        }
    }
    if (members) {
        for (int i = 0; i < entity.members.size() && card.rows.size() < kMaxRows; ++i) {
            if (!card.rows.contains(i)) {
                card.rows.append(i);
            }
        }
        card.omitted = static_cast<int>(entity.members.size() - card.rows.size());
    }
    const int rows = static_cast<int>(card.rows.size()) + (card.omitted ? 1 : 0);
    const int height = DiagramCard::kHeader + rows * DiagramCard::kRow + (rows ? kInset : 0);
    card.rect.setSize(QSizeF(kWidth, height));
    return card;
}

void addLinks(ProjectDiagram& scene, const QList<PythonEntity>& entities, const QHash<int, int>& indices) {
    for (int i = 0; i < scene.cards.size(); ++i) {
        for (const auto& edge : entities.at(scene.cards.at(i).entity).dependencies) {
            const int to = indices.value(edge.target, -1);
            if (to != -1 && to != i) {
                if (scene.links.size() >= kMaxLinks) {
                    scene.limited = true;
                    return;
                }
                scene.links.append({i, to, edge.point, false, {}});
            }
        }
    }
}

void select(ProjectDiagram& scene, const QList<PythonEntity>& entities, const DiagramRequest& request,
            const std::atomic_bool& cancel) {
    const auto query = request.query.trimmed();
    const bool focused = request.focus >= 0 && request.focus < entities.size();
    const auto allowed = focused ? neighbours(entities, request.focus) : QSet<int>{};
    QSet<int> linked;
    for (int i = 0; i < entities.size() && !cancel.load(); ++i) {
        if ((!focused || allowed.contains(i)) && contains(entities.at(i), query)) {
            scene.matches.append(i);
            for (const auto& edge : entities.at(i).dependencies) {
                linked.insert(i);
                linked.insert(edge.target);
            }
        }
    }
    std::stable_sort(scene.matches.begin(), scene.matches.end(), [&](int a, int b) {
        return entities.at(a).name.compare(entities.at(b).name, Qt::CaseInsensitive) < 0;
    });
    QHash<int, int> indices;
    auto add = [&](int id) {
        if (scene.cards.size() < kMaxCards && !indices.contains(id)) {
            indices.insert(id, static_cast<int>(scene.cards.size()));
            scene.cards.append(makeCard(id, entities.at(id), query, request.members));
        }
    };
    for (int id : {request.anchor, request.focus}) {
        if (scene.matches.contains(id)) {
            add(id);
        }
    }
    for (bool connected : {true, false}) {
        for (int id : std::as_const(scene.matches)) {
            if (linked.contains(id) == connected) {
                add(id);
            }
        }
    }
    scene.limited = scene.cards.size() < scene.matches.size();
    addLinks(scene, entities, indices);
}

// 先求可達性，互相可達的節點共用一欄，其餘節點排在所有相依項的右邊。
// Collapse mutually reachable nodes into one column. Other nodes sit to the right of their dependencies.
QList<QList<int>> columns(ProjectDiagram& scene, QList<int>& isolated) {
    const int count = static_cast<int>(scene.cards.size());
    std::array<std::bitset<kMaxCards>, kMaxCards> reach{};
    std::bitset<kMaxCards> linked;
    for (const auto& edge : std::as_const(scene.links)) {
        reach[edge.from].set(edge.to);
        linked.set(edge.from).set(edge.to);
    }
    for (int k = 0; k < count; ++k) {
        for (int i = 0; i < count; ++i) {
            if (reach[i][k]) {
                reach[i] |= reach[k];
            }
        }
    }
    for (auto& edge : scene.links) {
        edge.cycle = reach[edge.to][edge.from];
    }
    QList<int> ranks(count, -1);
    auto rank = [&](auto& self, int i) -> int {
        if (ranks.at(i) < 0) {
            ranks[i] = 0;
            for (int j = 0; j < count; ++j) {
                if (reach[i][j] && !reach[j][i]) {
                    ranks[i] = std::max(ranks.at(i), self(self, j) + 1);
                }
            }
        }
        return ranks.at(i);
    };
    QList<QList<int>> result;
    for (int i = 0; i < count; ++i) {
        if (!linked[i]) {
            isolated.append(i);
            continue;
        }
        const int layer = rank(rank, i);
        if (result.size() <= layer) {
            result.resize(layer + 1);
        }
        result[layer].append(i);
    }
    return result;
}

void place(ProjectDiagram& scene) {
    QList<int> isolated;
    const auto groups = columns(scene, isolated);
    QList<qreal> heights;
    qreal height = 0;
    for (const auto& group : groups) {
        qreal column = 0;
        for (int id : group) {
            column += scene.cards.at(id).rect.height() + kRowGap;
        }
        height = std::max(height, column);
        heights.append(column);
    }
    for (int i = 0; i < groups.size(); ++i) {
        qreal y = kMargin + (height - heights.at(i)) / 2;
        for (int id : groups.at(i)) {
            auto& box = scene.cards[id].rect;
            box.moveTo(kMargin + i * (kWidth + kColumnGap), y);
            y += box.height() + kRowGap;
        }
    }
    const int across = std::max(1, static_cast<int>(std::ceil(std::sqrt(isolated.size()))));
    qreal row = 0;
    for (int i = 0; i < isolated.size(); ++i) {
        if (i % across == 0) {
            height += row;
            row = 0;
        }
        auto& box = scene.cards[isolated.at(i)].rect;
        box.moveTo(kMargin + (i % across) * (kWidth + kColumnGap), kMargin + height);
        row = std::max(row, box.height() + kRowGap);
    }
    QRectF bounds;
    for (const auto& card : std::as_const(scene.cards)) {
        bounds = bounds.united(card.rect);
    }
    scene.size = QSizeF(bounds.right() + kMargin, bounds.bottom() + kMargin);
}

void routeLinks(ProjectDiagram& scene) {
    int lane = 0;
    for (auto& link : scene.links) {
        const auto& from = scene.cards.at(link.from).rect;
        const auto& to = scene.cards.at(link.to).rect;
        const bool right = link.cycle && from.top() > to.top();
        const QPointF start(right ? from.right() : from.left(), from.center().y());
        const QPointF end((link.cycle && !right) ? to.left() : to.right(), to.center().y());
        const qreal offset = kLaneGap * (++lane % kLaneCount);
        const qreal side = kColumnGap / 4 + offset;
        const qreal elbow = start.x() + (right ? side : -side);
        link.points = {start, QPointF(elbow, start.y())};
        if (start.x() - end.x() > kColumnGap) {
            // 跨越多欄時經過頂部的留白，不穿過中間卡片。
            // Long edges use the top gutter to avoid every intervening card.
            const qreal y = kMargin / 2 - offset;
            link.points << QPointF(elbow, y) << QPointF(end.x() + side, y) << QPointF(end.x() + side, end.y());
        } else if (start.y() != end.y()) {
            link.points.append(QPointF(elbow, end.y()));
        }
        link.points.append(end);
    }
}

bool matches(const PythonRoute& route, const QStringList& words) {
    if (words.isEmpty()) {
        return true;
    }
    const auto fields = QStringList{route.method, route.pattern, route.handler, route.name,
                                    route.point.path, frameworkName(route.framework)}.join(u' ');
    return std::all_of(words.begin(), words.end(), [&](const QString& word) {
        return fields.contains(word, Qt::CaseInsensitive);
    });
}

int compare(const PythonRoute& left, const PythonRoute& right, EndpointFilter::Column sort) {
    switch (sort) {
    case EndpointFilter::Method:
        return left.method.compare(right.method);
    case EndpointFilter::Handler:
        return left.handler.compare(right.handler, Qt::CaseInsensitive);
    case EndpointFilter::Framework:
        return frameworkName(left.framework).compare(frameworkName(right.framework));
    case EndpointFilter::Source:
        if (left.point.path == right.point.path) {
            return left.point.line - right.point.line;
        }
        return left.point.path.compare(right.point.path, Qt::CaseInsensitive);
    default:
        return left.pattern.compare(right.pattern, Qt::CaseInsensitive);
    }
}

}  // namespace

ProjectDiagram buildProjectDiagram(const PythonProject& project, const DiagramRequest& request,
                                   const std::atomic_bool& cancel) {
    ProjectDiagram scene;
    const auto& items = request.kind == DiagramKind::Classes ? project.classes : project.modules;
    select(scene, items, request, cancel);
    if (!scene.cards.isEmpty() && !cancel.load()) {
        place(scene);
        routeLinks(scene);
    }
    scene.cancelled = cancel.load();
    return scene;
}

QString frameworkName(PythonRoute::Framework framework) {
    switch (framework) {
    case PythonRoute::Flask:
        return QStringLiteral("Flask");
    case PythonRoute::FastAPI:
        return QStringLiteral("FastAPI");
    case PythonRoute::Django:
        return QStringLiteral("Django");
    }
    return {};
}

QList<int> matchingEndpoints(const PythonProject& project, const EndpointFilter& filter,
                             const std::atomic_bool& cancel) {
    const auto words = filter.query.simplified().split(u' ', Qt::SkipEmptyParts);
    QList<int> rows;
    for (int i = 0; i < project.routes.size() && !cancel.load(); ++i) {
        const auto& route = project.routes.at(i);
        if ((!filter.framework || *filter.framework == route.framework) && matches(route, words)) {
            rows.append(i);
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) {
        const int order = compare(project.routes.at(a), project.routes.at(b), filter.sort);
        return filter.order == Qt::AscendingOrder ? order < 0 : order > 0;
    });
    return rows;
}

}  // namespace je
