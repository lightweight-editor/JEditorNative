#pragma once

// 一個 Python 檔案裡和路由有關的事實（只給 PythonEndpoints 用）；跨檔案的連結由 PythonEndpoints 負責。
// What one Python file says about routes, for PythonEndpoints only, which links the files to each other.

#include "syntax/PythonEndpoints.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je::routes {

/// 靜態讀不出來的前綴（變數、f 字串）顯示成這個 / Shown for a prefix that cannot be read statically, such as a variable.
inline const QString kUnknownPrefix = QStringLiteral("…");

/// `from ..module import name`；name 空白表示模組本身 / An empty name means the module itself.
struct Import {
    int level = 0;
    QString module;
    QString name;
};

/// 用到某個 router 的地方：本檔案的第幾個，或匯入的名稱加上後面的屬性（users.router）。
/// A use of a router: its index in this file, or an imported name plus the attributes after it (users.router).
struct Ref {
    int local = -1;
    std::optional<Import> import;
    QStringList members;

    bool isEmpty() const { return local < 0 && !import; }
};

/// Flask／Blueprint、FastAPI／APIRouter、Django 的樣式清單，或 Django REST framework 的 router。
/// A Flask, Blueprint, FastAPI or APIRouter object, a Django pattern list or a Django REST framework router.
struct Router {
    HttpEndpoint::Framework framework = HttpEndpoint::Framework::Unknown;
    QString prefix;
    bool rest = false;
};

/// parent.include_router(child, prefix=…) 之類；parent 空白或解析不到就當成最上層。
/// parent.include_router(child, prefix=…) and the like. An empty or unresolved parent counts as the top level.
struct Mount {
    Ref child;
    Ref parent;
    QString prefix;
    /// Flask 註冊時給的 url_prefix 取代 Blueprint 自己的 / Flask's url_prefix on registration replaces the blueprint's own.
    bool replacesPrefix = false;
};

struct Route {
    HttpEndpoint endpoint;
    Ref router;
    /// 解析不到 router 就不是路由，例如 @cache.get("key") / Not a route unless its router resolves, such as @cache.get("key").
    bool needsRouter = false;
};

struct Facts {
    QString file;
    QList<Router> routers;
    QList<Route> routes;
    QList<Mount> mounts;
    /// 檔案結尾時每個名稱指的東西，給匯入它的檔案用 / What each name stands for at the end, for the files that import it.
    QHash<QString, Ref> names;

    bool isEmpty() const { return routers.isEmpty() && routes.isEmpty() && mounts.isEmpty(); }
};

/// 便宜的預先篩選：這種檔案才需要解析 / A cheap filter: only such a file needs a parse.
bool mayDeclareRoutes(const QString& text);
Facts readRoutes(const QString& text, const QString& file);

}  // namespace je::routes
