#pragma once

#include "syntax/PythonNodes.h"
#include "syntax/PythonProjectIndex.h"
#include "syntax/PythonRoutes.h"

namespace je::py::project {

inline constexpr int kMaxName = 256;
inline constexpr int kMaxDepth = 16;

/// 單次循序走訪。大量平層節點時避免從頭反覆查子節點，空欄位也不傳進 Tree-sitter。
/// A cursor walks wide sibling lists once. Optional fields can be absent in incomplete buffers.
template <typename Process>
void eachChild(TSNode parent, Process process) {
    if (isNull(parent)) {
        return;
    }
    auto cursor = ts_tree_cursor_new(parent);
    if (ts_tree_cursor_goto_first_child(&cursor)) {
        do {
            const auto node = ts_tree_cursor_current_node(&cursor);
            if (ts_node_is_named(node) && !ts_node_is_extra(node)) {
                process(node);
            }
        } while (ts_tree_cursor_goto_next_sibling(&cursor));
    }
    ts_tree_cursor_delete(&cursor);
}

inline TSNode firstChild(TSNode node) {
    return isNull(node) ? TSNode{} : ts_node_named_child(node, 0);
}

inline QString qualify(const QString& prefix, const QString& name) {
    return prefix.isEmpty() ? name : prefix + u'.' + name;
}

struct Source {
    QString path;
    QString module;
    QString text;
    QHash<QString, QString> aliases;
    QHash<QString, QString> bindings;

    NavigationPoint point(TSNode node) const;
    QString label(TSNode node) const;
    QString resolve(TSNode node) const;
};

struct Reference {
    int source;
    QString name;
    QString fallback;
    NavigationPoint point;
};

struct Collector {
    explicit Collector(const std::atomic_bool& token) : cancel(token) {}

    const std::atomic_bool& cancel;
    PythonProject result;
    QList<Reference> imports;
    QList<Reference> bases;
    int members = 0;
    RouteIndex routes;

    void readModule(Source& source, TSNode root);
    bool full() const;
};

void bindImports(Source& source, TSNode statement, Collector* out = nullptr, int id = -1);

}  // namespace je::py::project
