#include "syntax/PythonRelations.h"

#include "core/EditorNavigation.h"
#include "core/LspTypes.h"
#include "core/NavigationPreview.h"
#include "core/PathReference.h"
#include "syntax/SyntaxTree.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

#include <tree_sitter/api.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace je {

namespace {

constexpr qsizetype kMaxModuleChars = 512 * 1024;
constexpr qsizetype kMaxSourceChars = 24 * 1024 * 1024;
constexpr int kMaxFiles = 6000;
constexpr int kMaxTypes = 30000;
constexpr int kMaxItems = 500;
constexpr int kMaxEdges = 200000;
constexpr int kMaxNameChars = 512;

struct Definition {
    QString name;
    QString owner;
    NavigationPoint point;
    int first = 0;
    int last = 0;
};

struct Type {
    QString name;
    QStringList bases;
    NavigationPoint firstBase;
    int method = -1;
};

struct Module {
    QString name;
    QString path;
    QList<Definition> declarations;
    QList<Type> types;
    QHash<QString, QString> imports;
};

QString qualified(const QString& prefix, const QString& suffix) {
    return prefix.isEmpty() ? suffix : prefix + u'.' + suffix;
}

bool nodeIs(TSNode node, const char* type) {
    return !ts_node_is_null(node) && std::strcmp(ts_node_type(node), type) == 0;
}

TSNode field(TSNode node, const char* name) {
    if (ts_node_is_null(node)) {
        return {};
    }
    return ts_node_child_by_field_name(node, name, static_cast<uint32_t>(std::strlen(name)));
}

QString fragment(const QString& text, TSNode node) {
    if (ts_node_is_null(node)) {
        return {};
    }
    const qsizetype start = ts_node_start_byte(node) / 2;
    const qsizetype length = ts_node_end_byte(node) / 2 - start;
    return length <= kMaxNameChars ? text.mid(start, length) : QString();
}

QString absoluteImport(const Module& module, const QString& name) {
    if (!name.startsWith(u'.')) {
        return name;
    }
    auto package = module.name.split(u'.', Qt::SkipEmptyParts);
    if (QFileInfo(module.path).completeBaseName() != QStringLiteral("__init__") && !package.isEmpty()) {
        package.removeLast();
    }
    qsizetype offset = 1;
    while (offset < name.size() && name.at(offset) == u'.') {
        if (package.size() <= 1) {
            return {};
        }
        package.removeLast();
        ++offset;
    }
    if (offset < name.size()) {
        package.append(name.sliced(offset));
    }
    return package.join(u'.');
}

void readImports(Module& module, const QString& text, TSNode statement) {
    const auto from = field(statement, "module_name");
    const QString prefix = absoluteImport(module, fragment(text, from));
    if (!ts_node_is_null(from) && prefix.isEmpty()) {
        return;
    }
    for (uint32_t i = 0; i < ts_node_named_child_count(statement); ++i) {
        const auto node = ts_node_named_child(statement, i);
        if (ts_node_eq(node, from)) {
            continue;
        }
        if (nodeIs(node, "aliased_import")) {
            const auto original = fragment(text, field(node, "name"));
            const auto alias = fragment(text, field(node, "alias"));
            module.imports.insert(alias, qualified(prefix, original));
        } else if (nodeIs(node, "dotted_name") || nodeIs(node, "identifier")) {
            const QString local = fragment(text, node).section(u'.', 0, 0);
            module.imports.insert(local, qualified(prefix, local));
        }
    }
}

TSNode unwrapped(TSNode node) {
    return nodeIs(node, "decorated_definition") ? field(node, "definition") : node;
}

void addDefinition(Module& module, const QString& text, TSNode statement, const QString& owner) {
    const auto name = field(unwrapped(statement), "name");
    const auto label = fragment(text, name);
    if (label.isEmpty()) {
        return;
    }
    const auto at = ts_node_start_point(name);
    module.declarations.append({label, owner,
                                {module.path, static_cast<int>(at.row), static_cast<int>(at.column / 2)},
                                static_cast<int>(ts_node_start_point(statement).row),
                                static_cast<int>(ts_node_end_point(statement).row)});
}

void readClass(Module& module, const QString& text, TSNode statement) {
    const auto node = unwrapped(statement);
    const auto name = fragment(text, field(node, "name"));
    if (name.isEmpty()) {
        return;
    }
    Type type{qualified(module.name, name)};
    addDefinition(module, text, statement, {});
    const auto bases = field(node, "superclasses");
    for (uint32_t i = 0; !ts_node_is_null(bases) && i < ts_node_named_child_count(bases); ++i) {
        auto base = ts_node_named_child(bases, i);
        if (nodeIs(base, "subscript")) {
            base = field(base, "value");
        }
        if (!nodeIs(base, "identifier") && !nodeIs(base, "attribute")) {
            continue;
        }
        const auto raw = fragment(text, base);
        const auto head = raw.section(u'.', 0, 0);
        if (!head.isEmpty()) {
            if (type.firstBase.path.isEmpty()) {
                const auto last = nodeIs(base, "attribute") ? field(base, "attribute") : base;
                const auto pos = ts_node_start_point(last);
                type.firstBase = {module.path, static_cast<int>(pos.row), static_cast<int>(pos.column / 2)};
            }
            type.bases.append(module.imports.value(head, qualified(module.name, head)) + raw.sliced(head.size()));
        }
    }
    const auto body = field(node, "body");
    for (uint32_t i = 0; !ts_node_is_null(body) && i < ts_node_named_child_count(body); ++i) {
        const auto child = ts_node_named_child(body, i);
        if (nodeIs(unwrapped(child), "function_definition")) {
            addDefinition(module, text, child, name);
        }
    }
    module.types.append(std::move(type));
}

Module readModule(const QString& text, const QString& path, const QString& moduleName) {
    Module module;
    module.path = path;
    module.name = moduleName;
    if (text.isEmpty() || text.size() > kMaxModuleChars) {
        return module;
    }
    std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(), &ts_parser_delete);
    const auto* grammar = grammarFor(QStringLiteral("python"));
    if (!parser || !grammar || !ts_parser_set_language(parser.get(), grammar)) {
        return module;
    }
    std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree(
        ts_parser_parse_string_encoding(parser.get(), nullptr, reinterpret_cast<const char*>(text.utf16()),
                                        static_cast<uint32_t>(text.size() * 2), TSInputEncodingUTF16LE),
        &ts_tree_delete);
    if (!tree) {
        return module;
    }
    const auto root = ts_tree_root_node(tree.get());
    for (uint32_t i = 0; i < ts_node_named_child_count(root); ++i) {
        const auto statement = ts_node_named_child(root, i);
        const auto node = unwrapped(statement);
        if (nodeIs(node, "import_statement") || nodeIs(node, "import_from_statement")) {
            readImports(module, text, node);
        } else if (nodeIs(node, "class_definition")) {
            readClass(module, text, statement);
        } else if (nodeIs(node, "function_definition")) {
            addDefinition(module, text, statement, {});
        }
    }
    return module;
}

QString moduleFor(const RelationRequest& request, const QString& path) {
    QString root = request.root;
    const auto key = pathKey(path);
    qsizetype longest = 0;
    for (const auto& candidate : request.sourceRoots) {
        if (candidate.size() > longest && key.startsWith(pathKey(candidate) + u'/')) {
            root = candidate;
            longest = candidate.size();
        }
    }
    return pythonModuleName(root.isEmpty() ? QFileInfo(path).absolutePath() : root, path);
}

QString subjectName(QString name) {
    if (name.startsWith(QStringLiteral("test_"))) {
        return name.sliced(5);
    }
    if (name.endsWith(QStringLiteral("_test"))) {
        name.chop(5);
    }
    return name;
}

RelationTarget target(const Module& module, const Definition& def) {
    const auto name = qualified(def.owner, def.name);
    return {qualified(module.name, name), def.point};
}

struct Graph {
    Definition focus;
    QString stem;
    QString sourceModule;
    QList<Type> types;
    QHash<QString, int> index;
    PythonRelations result;

    void addTarget(const RelationTarget& item) {
        if (result.related.size() < kMaxItems) {
            result.related.append(item);
        } else {
            result.limited = true;
        }
    }

    void collectRelated(const Module& module) {
        const bool tests = isTestFile(module.path) != isTestFile(focus.point.path);
        const bool stub = module.path.endsWith(QStringLiteral(".pyi")) != focus.point.path.endsWith(QStringLiteral(".pyi"));
        const auto name = QFileInfo(module.path).completeBaseName();
        if ((!tests && (!stub || module.name != sourceModule)) || subjectName(name) != stem) {
            return;
        }
        const auto before = result.related.size();
        for (const auto& def : module.declarations) {
            if ((tests && subjectName(def.name) == subjectName(focus.name))
                || (!tests && def.name == focus.name && def.owner == focus.owner)) {
                addTarget(target(module, def));
            }
        }
        if (result.related.size() == before && !module.path.endsWith(QStringLiteral(".pyi"))) {
            addTarget({module.name, {module.path, 0, 0}});
        }
    }

    void add(const Module& module, bool current) {
        if (!current) {
            collectRelated(module);
        }
        if (focus.owner.isEmpty()) {
            return;
        }
        QHash<QString, Definition> matches;
        for (const auto& def : module.declarations) {
            if (!def.owner.isEmpty() && def.name == focus.name) {
                matches.insert(qualified(module.name, def.owner), def);
            }
        }
        for (auto type : module.types) {
            if (types.size() >= kMaxTypes) {
                result.limited = true;
                break;
            }
            if (index.contains(type.name)) {
                continue;
            }
            const auto def = matches.constFind(type.name);
            if (def != matches.cend()) {
                type.method = static_cast<int>(result.methods.size());
                result.methods.append(MethodNode{target(module, *def)});
                if (current && def->owner == focus.owner) {
                    result.root = type.method;
                    result.firstBase = type.firstBase;
                    result.method = focus.name;
                }
            }
            index.insert(type.name, static_cast<int>(types.size()));
            types.append(std::move(type));
        }
    }
};

// 只連到每條繼承路徑上最近的實作，跳過沒有覆寫的中間類別。去重也會擋下菱形繼承的重複結果。
// Connect the nearest implementation along each branch, skipping non-overrides and deduplicating diamonds.
QList<int> nearestParents(const Graph& graph, int start, int& budget) {
    QList<int> parents;
    QSet<int> seen{start};
    QList<int> queue{start};
    for (qsizetype i = 0; i < queue.size() && budget > 0; ++i) {
        const auto& type = graph.types.at(queue.at(i));
        for (const auto& name : type.bases) {
            if (--budget <= 0) {
                return parents;
            }
            const int id = graph.index.value(name, -1);
            if (id < 0 || seen.contains(id)) {
                continue;
            }
            seen.insert(id);
            const auto& base = graph.types.at(id);
            if (base.method >= 0) {
                parents.append(base.method);
            } else {
                queue.append(id);
            }
        }
    }
    return parents;
}

bool introducesCycle(const QList<MethodNode>& methods, int from, int to, int& budget) {
    QSet<int> seen;
    QList<int> queue{to};
    for (qsizetype i = 0; i < queue.size(); ++i) {
        const int node = queue.at(i);
        if (--budget <= 0 || node == from) {
            return true;
        }
        if (!seen.contains(node)) {
            seen.insert(node);
            queue.append(methods.at(node).parents);
        }
    }
    return false;
}

void connectGraph(Graph& graph, const std::atomic_bool& cancel) {
    int budget = kMaxEdges;
    auto& result = graph.result;
    auto& methods = result.methods;
    for (int i = 0; i < graph.types.size() && !cancel.load() && budget > 0; ++i) {
        const int id = graph.types.at(i).method;
        if (id < 0) {
            continue;
        }
        for (const int parent : nearestParents(graph, i, budget)) {
            if (methods.at(parent).overrides.size() >= kMaxItems || methods.at(id).parents.size() >= kMaxItems) {
                result.limited = true;
                continue;
            }
            if (!introducesCycle(methods, id, parent, budget)) {
                methods[id].parents.append(parent);
                methods[parent].overrides.append(id);
            }
        }
    }
    result.limited |= budget <= 0;
    if (result.root >= 0) {
        const auto& root = methods.at(result.root);
        for (const int id : root.parents) {
            graph.addTarget(methods.at(id).target);
        }
        for (const int id : root.overrides) {
            graph.addTarget(methods.at(id).target);
        }
    }
}

void scanProject(Graph& graph, const RelationRequest& request, const std::atomic_bool& cancel) {
    const QDir directory(request.root);
    int files = 0;
    qsizetype characters = 0;
    QSet<QString> visited{pathKey(request.source.path)};
    // 實作優先，只有缺少該類別時才使用存根。
    // Prefer implementations and use a stub only for classes not seen in source.
    for (const QString& suffix : {QStringLiteral(".py"), QStringLiteral(".pyi")}) {
        for (const auto& relative : request.files) {
            if (cancel.load()) {
                return;
            }
            if (!relative.endsWith(suffix)) {
                continue;
            }
            if (graph.focus.owner.isEmpty() && subjectName(QFileInfo(relative).completeBaseName()) != graph.stem) {
                continue;
            }
            const QString path = QDir::cleanPath(directory.filePath(relative));
            const auto key = pathKey(path);
            if (visited.contains(key)) {
                continue;
            }
            if (++files > kMaxFiles || characters >= kMaxSourceChars || graph.types.size() >= kMaxTypes) {
                graph.result.limited = true;
                return;
            }
            visited.insert(key);
            const auto text = navigationText(path, request.buffers);
            characters += text.size();
            if (text.size() > kMaxModuleChars) {
                graph.result.limited = true;
                continue;
            }
            if (!text.contains(QStringLiteral("class")) && subjectName(QFileInfo(path).completeBaseName()) != graph.stem) {
                continue;
            }
            graph.add(readModule(text, path, moduleFor(request, path)), false);
        }
    }
}

}  // namespace

PythonRelations pythonRelations(const RelationRequest& request, const std::atomic_bool& cancel) {
    if (cancel.load() || request.source.path.isEmpty()) {
        return {};
    }
    const auto& path = request.source.path;
    const auto current = readModule(navigationText(path, request.buffers), path, moduleFor(request, path));
    Graph graph;
    graph.sourceModule = current.name;
    graph.focus.point = request.source;
    graph.stem = subjectName(QFileInfo(path).completeBaseName());
    for (const auto& def : current.declarations) {
        if (def.first <= request.source.line && request.source.line <= def.last) {
            graph.focus = def;
        }
    }
    graph.add(current, true);
    scanProject(graph, request, cancel);
    connectGraph(graph, cancel);
    if (cancel.load()) {
        return {};
    }
    return std::move(graph.result);
}

}  // namespace je
