#include "syntax/PythonEndpoints.h"

#include "core/NavigationPreview.h"
#include "syntax/PythonRouteFacts.h"

#include <QDir>
#include <QSet>

#include <functional>
#include <memory>
#include <optional>

namespace je {

namespace {

using Framework = HttpEndpoint::Framework;
using namespace routes;

constexpr int kMaxFiles = 20000;
constexpr int kMaxEndpoints = 5000;
// 一個 router 最多展開成幾個前綴，避免互相掛載的清單爆量 / How many prefixes one router may get, so that lists mounted into
// each other cannot explode.
constexpr int kMaxPrefixes = 50;
constexpr int kMaxImportHops = 16;

QString joined(Framework framework, const QString& prefix, const QString& path) {
    // Django 把兩段樣式直接相接，後一段的 ^ 沒有意義 / Django concatenates patterns, where the second ^ means nothing.
    const QString rest = framework == Framework::Django && !prefix.isEmpty() && path.startsWith(u'^') ? path.mid(1) : path;
    if (prefix.isEmpty() || rest.isEmpty()) {
        return prefix + rest;
    }
    if (framework != Framework::Django && prefix.endsWith(u'/') && rest.startsWith(u'/')) {
        return prefix + rest.mid(1);
    }
    const bool slash = framework == Framework::Flask && !prefix.endsWith(u'/') && !rest.startsWith(u'/');
    return slash ? prefix + u'/' + rest : prefix + rest;
}

QString folderOf(const QString& path) {
    return path.contains(u'/') ? path.section(u'/', 0, -2) : QString();
}

QString inside(const QString& folder, const QString& name) {
    return folder.isEmpty() ? name : name.isEmpty() ? folder : folder + u'/' + name;
}

bool isTestFile(const QString& file) {
    const QString name = file.section(u'/', -1);
    const QStringList folders = folderOf(file).split(u'/');
    return name.startsWith(QLatin1String("test_")) || name.endsWith(QLatin1String("_test.py")) || name == QLatin1String("conftest.py")
           || folders.contains(QLatin1String("tests")) || folders.contains(QLatin1String("test"));
}

/// 一個模組（沒有副檔名的路徑），或某個檔案裡的一個 router / A module (its path without the suffix) or one router of a file.
struct Target {
    QString path;
    int router = -1;
};

/// 照 Python 的規則在專案的檔案之間找匯入的名稱，不執行任何程式。
/// Finds imported names among the project's files by Python's rules, without running anything.
class ModuleGraph {
public:
    using Reader = std::function<QString(const QString& file)>;

    ModuleGraph(const QStringList& files, Reader read) : read_(std::move(read)) {
        for (const QString& file : files) {
            files_.insert(file);
            for (QString folder = folderOf(file); !folder.isEmpty() && !folders_.contains(folder); folder = folderOf(folder)) {
                folders_.insert(folder);
            }
        }
    }

    void add(Facts facts) {
        const QString file = facts.file;
        facts_.insert(file, std::make_shared<const Facts>(std::move(facts)));
    }

    std::optional<Target> resolve(const QString& file, const Ref& ref, int hops = kMaxImportHops) {
        std::optional<Target> target;
        if (ref.local >= 0) {
            target = Target{file, ref.local};
        } else if (ref.import) {
            const auto module = findModule(file, *ref.import);
            target = !module ? std::nullopt
                     : ref.import->name.isEmpty() ? std::optional(Target{*module})
                                                  : member(*module, ref.import->name, hops - 1);
        }
        for (const QString& name : ref.members) {
            if (!target) {
                break;
            }
            // DRF 的 router.urls 就是那個 router 的樣式清單 / The urls of a DRF router are that router's pattern list.
            const bool urls = target->router >= 0 && name == QLatin1String("urls") && router(*target).rest;
            target = urls ? target : target->router >= 0 ? std::nullopt : member(target->path, name, hops - 1);
        }
        return target;
    }

    /// include() 指到模組時，用的是它的 urlpatterns / An include() of a module means that module's urlpatterns.
    std::optional<Target> resolveRouter(const QString& file, const Ref& ref) {
        auto target = resolve(file, ref);
        if (target && target->router < 0) {
            target = member(target->path, QStringLiteral("urlpatterns"), kMaxImportHops);
        }
        return target && target->router >= 0 ? target : std::nullopt;
    }

    const Router& router(const Target& target) { return facts(target.path)->routers.at(target.router); }

private:
    // 沒有路由的檔案不留在記憶體裡，需要它轉出的名稱時再讀 / A file without routes is not kept, and is read when a name that
    // it passes on is needed.
    std::shared_ptr<const Facts> facts(const QString& file) {
        auto& entry = facts_[file];
        if (!entry) {
            entry = std::make_shared<const Facts>(readRoutes(read_(file), file));
        }
        return entry;
    }

    QString fileOf(const QString& module) const {
        for (const QString& file : {module + QStringLiteral(".py"), inside(module, QStringLiteral("__init__.py"))}) {
            if (files_.contains(file)) {
                return file;
            }
        }
        return {};
    }

    bool exists(const QString& module) const { return folders_.contains(module) || !fileOf(module).isEmpty(); }

    // 模組自己的名稱優先，再來才是子模組 / A name of the module itself comes before a submodule.
    std::optional<Target> member(const QString& module, const QString& name, int hops) {
        if (hops <= 0) {
            return {};
        }
        if (const QString file = fileOf(module); !file.isEmpty()) {
            const auto known = facts(file);
            const auto found = known->names.constFind(name);
            if (found != known->names.cend()) {
                // `from . import users` 寫在 __init__.py 裡時會指回自己 / `from . import users` in __init__.py points back here.
                const bool self = found->import && found->import->name == name && findModule(file, *found->import) == module;
                if (!self) {
                    return resolve(file, *found, hops);
                }
            }
        }
        const QString child = inside(module, name);
        return exists(child) ? std::optional(Target{child}) : std::nullopt;
    }

    std::optional<QString> findModule(const QString& file, const Import& import) {
        const QString path = QString(import.module).replace(u'.', u'/');
        QString folder = folderOf(file);
        if (import.level > 0) {
            for (int up = 1; up < import.level; ++up) {
                folder = folderOf(folder);
            }
            const QString module = inside(folder, path);
            return module.isEmpty() || exists(module) ? std::optional(module) : std::nullopt;
        }
        const QString key = folder + u'\n' + path;
        auto known = modules_.constFind(key);
        if (known == modules_.cend()) {
            known = modules_.insert(key, findAbsolute(folder, path));
        }
        return known->isEmpty() ? std::nullopt : std::optional(*known);
    }

    // 匯入的根目錄通常是套件外面最近的資料夾；專案若另外改了 sys.path，只接受唯一符合的檔案
    // The import root is usually the nearest folder outside the package. For a project that changes sys.path, only a single
    // matching file is accepted.
    QString findAbsolute(const QString& start, const QString& path) const {
        QStringList packages;
        for (QString folder = start;; folder = folderOf(folder)) {
            if (files_.contains(inside(folder, QStringLiteral("__init__.py")))) {
                packages.append(folder);
            } else if (exists(inside(folder, path))) {
                return inside(folder, path);
            }
            if (folder.isEmpty()) {
                break;
            }
        }
        for (const QString& folder : packages) {
            if (exists(inside(folder, path))) {
                return inside(folder, path);
            }
        }
        QString match;
        const QString suffix = u'/' + path + QStringLiteral(".py");
        for (const QString& file : files_) {
            if (path.contains(u'/') && file.endsWith(suffix)) {
                if (!match.isEmpty()) {
                    return {};
                }
                match = file.chopped(3);
            }
        }
        return match;
    }

    Reader read_;
    QSet<QString> files_;
    QSet<QString> folders_;
    QHash<QString, std::shared_ptr<const Facts>> facts_;
    QHash<QString, QString> modules_;
};

/// 把掛載關係接起來，算出每個 router 的完整前綴 / Joins the mounts to find the full prefixes of every router.
class RouteLinker {
public:
    explicit RouteLinker(ModuleGraph& modules) : modules_(modules) {}

    void addMounts(const Facts& facts) {
        for (const Mount& mount : facts.mounts) {
            const auto child = modules_.resolveRouter(facts.file, mount.child);
            // 測試常自己建一個 app 來掛要測的 router，那不是真正的網址
            // Tests often mount the router under test into an app of their own, which is not its real URL.
            if (!child || (isTestFile(facts.file) && !isTestFile(child->path))) {
                continue;
            }
            mounts_[key(*child)].append({modules_.resolveRouter(facts.file, mount.parent), mount.prefix, mount.replacesPrefix});
        }
    }

    /// 一個路由的所有完整網址；不是路由時是空的 / Every full URL of a route, or nothing when it is no route after all.
    QList<HttpEndpoint> expand(const Facts& facts, const Route& route) {
        const auto router = modules_.resolveRouter(facts.file, route.router);
        if (!router) {
            return route.needsRouter ? QList<HttpEndpoint>{} : QList<HttpEndpoint>{route.endpoint};
        }
        QList<HttpEndpoint> endpoints;
        const Framework framework = modules_.router(*router).framework;
        for (const QString& prefix : prefixes(*router)) {
            HttpEndpoint endpoint = route.endpoint;
            endpoint.framework = framework;
            endpoint.path = joined(framework, prefix, endpoint.path);
            endpoints.append(std::move(endpoint));
        }
        return endpoints;
    }

    bool isLimited() const { return limited_; }

private:
    struct Place {
        std::optional<Target> parent;
        QString prefix;
        bool replacesPrefix;
    };
    using Key = QPair<QString, int>;

    static Key key(const Target& target) { return {target.path, target.router}; }

    QStringList prefixes(const Target& target) {
        const Key id = key(target);
        if (const auto known = prefixes_.constFind(id); known != prefixes_.cend()) {
            return *known;
        }
        const Router router = modules_.router(target);
        // 先放自己的前綴：掛載關係繞回來時就停在這裡 / Its own prefix goes in first, so that a cycle of mounts ends here.
        prefixes_.insert(id, {router.prefix});
        QStringList result;
        for (const Place& place : mounts_.value(id)) {
            const QStringList outer = place.parent ? prefixes(*place.parent) : QStringList{QString()};
            for (const QString& prefix : outer) {
                const QString mounted = joined(router.framework, prefix, place.prefix);
                const QString full = place.replacesPrefix ? mounted : joined(router.framework, mounted, router.prefix);
                if (result.size() >= kMaxPrefixes) {
                    limited_ = true;
                } else if (!result.contains(full)) {
                    result.append(full);
                }
            }
        }
        if (!result.isEmpty()) {
            prefixes_.insert(id, result);
        }
        return prefixes_.value(id);
    }

    ModuleGraph& modules_;
    QHash<Key, QList<Place>> mounts_;
    QHash<Key, QStringList> prefixes_;
    bool limited_ = false;
};

/// files 相對於專案；read 給內容，locate 給端點顯示的路徑 / files are relative to the project, read returns their text and locate
/// the path that an endpoint shows.
EndpointScan linkedEndpoints(const QStringList& files, const ModuleGraph::Reader& read,
                             const std::function<QString(const QString&)>& locate, const std::atomic_bool& cancel) {
    ModuleGraph modules(files, read);
    QList<Facts> relevant;
    for (const QString& file : files) {
        if (cancel.load(std::memory_order_relaxed)) {
            return {};
        }
        const QString text = read(file);
        if (Facts facts = mayDeclareRoutes(text) ? readRoutes(text, file) : Facts{}; !facts.isEmpty()) {
            modules.add(facts);
            relevant.append(std::move(facts));
        }
    }
    RouteLinker linker(modules);
    for (const Facts& facts : std::as_const(relevant)) {
        linker.addMounts(facts);
    }
    EndpointScan scan;
    for (const Facts& facts : std::as_const(relevant)) {
        if (cancel.load(std::memory_order_relaxed)) {
            return {};
        }
        for (const Route& route : facts.routes) {
            for (HttpEndpoint& endpoint : linker.expand(facts, route)) {
                if (scan.endpoints.size() >= kMaxEndpoints) {
                    scan.limited = true;
                    return scan;
                }
                endpoint.file = locate(facts.file);
                scan.endpoints.append(std::move(endpoint));
            }
        }
    }
    scan.limited = linker.isLimited();
    return scan;
}

}  // namespace

QList<HttpEndpoint> pythonEndpoints(const QString& text, const QString& file) {
    const std::atomic_bool cancel = false;
    return linkedEndpoints({file}, [&text](const QString&) { return text; }, [](const QString& path) { return path; }, cancel).endpoints;
}

EndpointScan scanEndpoints(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers,
                           const std::atomic_bool& cancel) {
    QStringList sources;
    bool limited = false;
    for (const QString& relative : files) {
        if (relative.endsWith(QLatin1String(".py"), Qt::CaseInsensitive)) {
            if (sources.size() >= kMaxFiles) {
                limited = true;
                break;
            }
            sources.append(relative);
        }
    }
    const QDir base(root);
    const auto locate = [&base](const QString& relative) { return QDir::cleanPath(base.filePath(relative)); };
    EndpointScan scan = linkedEndpoints(
        sources, [&](const QString& relative) { return navigationText(locate(relative), buffers); }, locate, cancel);
    scan.limited |= limited;
    return scan;
}

}  // namespace je
