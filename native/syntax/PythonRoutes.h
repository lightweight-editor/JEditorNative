#pragma once

#include "core/PythonProject.h"

#include <QHash>

#include <atomic>
#include <optional>

#include <tree_sitter/api.h>

namespace je::py::project {

struct Source;

// 宣告和掛載的位置可能在不同模組。整個專案讀完後，才用本機匯入關係組合前綴。
// Declarations and registrations can live in different modules. Join them only after reading all sources.
struct Mount {
    PythonRoute::Framework framework;
    QString child;
    QString prefix;
};

struct Declaration {
    PythonRoute route;
    bool sharedVerb = false;  // get、post 等修飾器由物件類型判定 / get, post, etc. depend on the receiver.
};

struct Router {
    std::optional<PythonRoute::Framework> framework;
    QString prefix;
    QList<Declaration> declarations;
    QList<Mount> mounts;
    bool mounted = false;
    bool ambiguous = false;
};

class RouteIndex {
public:
    void collect(const Source& source, TSNode root, const std::atomic_bool& cancel);
    void resolve(PythonProject& project, const std::atomic_bool& cancel);
    void define(const QString& key, PythonRoute::Framework framework, const QString& prefix);
    void add(const QString& key, Mount mount);
    void add(const QString& key, Declaration declaration);
    bool full() const;

private:
    QHash<QString, Router> routers_;
    QStringList order_;
    int count_ = 0;
};

}  // namespace je::py::project
