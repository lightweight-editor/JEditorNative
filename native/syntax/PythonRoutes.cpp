#include "syntax/PythonProjectInternal.h"

#include <QSet>

namespace je::py::project {
namespace {

constexpr int kMaxDeclarations = 6000;
constexpr int kMaxRoutes = 4000;
constexpr int kMaxSteps = 24000;
constexpr int kMaxPattern = 1024;

QString join(const QString& prefix, const QString& tail, PythonRoute::Framework framework) {
    if (prefix.isEmpty() || tail.isEmpty()) {
        return prefix + tail;
    }
    if (framework == PythonRoute::Django) {
        return prefix + (tail.startsWith(u'^') ? tail.sliced(1) : tail);
    }
    if (prefix.endsWith(u'/') && tail.startsWith(u'/')) {
        return prefix + tail.sliced(1);
    }
    return prefix + tail;
}

struct Expand {
    Expand(PythonProject& project, const QHash<QString, Router>& routers, const std::atomic_bool& cancel)
        : project(project), routers(routers), cancel(cancel) {}

    PythonProject& project;
    const QHash<QString, Router>& routers;
    const std::atomic_bool& cancel;
    QHash<QString, NavigationPoint> handlers;
    QSet<QString> visited;
    QSet<QString> active;
    int steps = 0;

    bool stopped() const {
        return cancel.load() || steps >= kMaxSteps || project.routes.size() >= kMaxRoutes;
    }

    void resolveHandlers() {
        for (const auto& module : std::as_const(project.modules)) {
            for (const auto& member : module.members) {
                const auto key = qualify(module.name, member.name);
                handlers.insert(key, handlers.contains(key) ? NavigationPoint{} : member.point);
            }
        }
    }

    void emitRoute(const QString& prefix, PythonRoute::Framework framework, const Declaration& entry) {
        ++steps;
        auto route = entry.route;
        if (route.framework != framework && (!entry.sharedVerb || framework == PythonRoute::Django)) {
            return;
        }
        route.framework = framework;
        route.pattern = join(prefix, route.pattern, framework);
        if (route.pattern.size() > kMaxPattern) {
            project.limited = true;
            return;
        }
        if (route.target.path.isEmpty()) {
            route.target = handlers.value(route.handler);
        }
        project.routes.append(std::move(route));
    }

    void visit(const QString& key, const QString& prefix) {
        ++steps;
        if (active.contains(key) || active.size() >= kMaxDepth || prefix.size() > kMaxPattern) {
            project.limited = true;
            return;
        }
        const auto found = routers.constFind(key);
        if (found == routers.cend() || !found->framework || found->ambiguous) {
            return;
        }
        active.insert(key);
        visited.insert(key);
        const auto family = *found->framework;
        for (const auto& entry : found->declarations) {
            if (stopped()) {
                break;
            }
            emitRoute(prefix, family, entry);
        }
        for (const auto& mount : found->mounts) {
            if (stopped()) {
                break;
            }
            ++steps;
            const auto child = routers.constFind(mount.child);
            if (family != mount.framework || child == routers.cend() || child->framework != family) {
                continue;
            }
            // Flask 的註冊前綴會覆蓋 Blueprint 的前綴。FastAPI 的兩層前綴則要串接。
            // Flask registration overrides a blueprint's default prefix. FastAPI composes both prefixes.
            const auto part = family == PythonRoute::Flask && !mount.prefix.isNull()
                                  ? mount.prefix : join(mount.prefix, child->prefix, family);
            visit(mount.child, join(prefix, part, family));
        }
        active.remove(key);
    }

    void run(const QStringList& order) {
        resolveHandlers();
        // 先走入口，再以宣告順序走沒有入口的循環群。不同前綴的合法重複掛載都保留。
        // Start at roots, then cover rootless cycles in declaration order. Keep distinct mount prefixes.
        for (bool cycles : {false, true}) {
            for (const auto& key : order) {
                if (stopped()) {
                    project.limited = true;
                    return;
                }
                const auto router = routers.constFind(key);
                if (visited.contains(key) || router->mounted != cycles) {
                    continue;
                }
                if (router->framework == PythonRoute::Django && !key.endsWith(QStringLiteral(".urlpatterns"))) {
                    continue;
                }
                visit(key, router->prefix);
            }
        }
    }
};

}  // namespace

bool RouteIndex::full() const {
    return count_ >= kMaxDeclarations;
}

void RouteIndex::define(const QString& key, PythonRoute::Framework framework, const QString& prefix) {
    if (full()) {
        return;
    }
    auto& router = routers_[key];
    if (router.framework) {
        if (router.framework != framework || framework != PythonRoute::Django) {
            router.ambiguous = true;
        }
        return;
    }
    ++count_;
    order_.append(key);
    router.framework = framework;
    router.prefix = prefix;
}

void RouteIndex::add(const QString& key, Mount mount) {
    if (!full()) {
        ++count_;
        routers_[key].mounts.append(std::move(mount));
    }
}

void RouteIndex::add(const QString& key, Declaration declaration) {
    if (!full()) {
        ++count_;
        routers_[key].declarations.append(std::move(declaration));
    }
}

void RouteIndex::resolve(PythonProject& project, const std::atomic_bool& cancel) {
    project.limited = project.limited || full();
    if (order_.isEmpty() || cancel.load()) {
        return;
    }
    for (const auto& key : std::as_const(order_)) {
        auto& parent = routers_[key];
        for (auto& mount : parent.mounts) {
            if (mount.framework == PythonRoute::Django && !routers_.contains(mount.child)) {
                mount.child = qualify(mount.child, QStringLiteral("urlpatterns"));
            }
            auto child = routers_.find(mount.child);
            if (!parent.ambiguous && parent.framework == mount.framework && child != routers_.end()
                && child->framework == parent.framework) {
                child->mounted = true;
            }
        }
    }
    Expand(project, routers_, cancel).run(order_);
}

}  // namespace je::py::project
