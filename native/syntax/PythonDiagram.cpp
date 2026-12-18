#include "syntax/PythonDiagram.h"

#include "core/LspTypes.h"
#include "core/NavigationPreview.h"
#include "syntax/PythonIntentions.h"
#include "syntax/PythonNodes.h"

#include <QFileInfo>
#include <QSet>

#include <algorithm>

namespace je {

namespace {

constexpr qsizetype kMaxFileChars = 512 * 1024;
constexpr int kMaxFiles = 500;
constexpr int kMaxClasses = 300;
constexpr int kMaxExternal = 60;
constexpr int kMaxMembers = 40;
constexpr qsizetype kMaxSignatureChars = 60;
// 走訪深度上限，避免病態的深層巢狀耗盡堆疊 / A depth limit so pathological nesting cannot exhaust the stack.
constexpr int kMaxDepth = 32;

struct Reader {
    const QString& text;
    QString file;
    QList<DiagramClass>& classes;
};

void addMember(QStringList& members, const QString& member) {
    if (members.size() < kMaxMembers && !member.isEmpty() && !members.contains(member)) {
        members.append(member);
    }
}

// 方法顯示成 name(參數)，省略 self／cls，過長時截斷 / A method as name(parameters), without self or cls, elided when long.
QString methodLabel(const QString& text, TSNode function) {
    QString parameters = py::textOf(text, py::field(function, "parameters")).simplified();
    if (parameters.startsWith(u'(') && parameters.endsWith(u')')) {
        parameters = parameters.mid(1, parameters.size() - 2).trimmed();
    }
    for (const QString receiver : {QStringLiteral("self"), QStringLiteral("cls")}) {
        if (parameters == receiver) {
            parameters.clear();
        } else if (parameters.startsWith(receiver + u',')) {
            parameters = parameters.mid(receiver.size() + 1).trimmed();
        }
    }
    if (parameters.size() > kMaxSignatureChars) {
        parameters = parameters.left(kMaxSignatureChars - 1) + u'…';
    }
    return QStringLiteral("%1(%2)").arg(py::textOf(text, py::field(function, "name")), parameters);
}

// __init__ 裡指定給 self.x 的屬性 / Attributes assigned to self.x inside __init__.
void readInstanceFields(const QString& text, TSNode function, QStringList& fields) {
    for (const TSNode assignment : py::descendants(py::field(function, "body"), "assignment")) {
        const TSNode target = py::field(assignment, "left");
        if (py::is(target, "attribute") && py::textOf(text, py::field(target, "object")) == QLatin1String("self")) {
            addMember(fields, py::textOf(text, py::field(target, "attribute")));
        }
    }
}

QStringList basesOf(const QString& text, TSNode cls) {
    QStringList bases;
    for (const TSNode base : py::namedChildren(py::field(cls, "superclasses"))) {
        const QString name = py::textOf(text, base);
        if ((py::is(base, "identifier") || py::is(base, "attribute")) && name != QLatin1String("object")) {
            bases.append(name);
        }
    }
    return bases;
}

void readClass(Reader& reader, TSNode cls, const QString& outer, int depth);

void readBody(Reader& reader, TSNode body, DiagramClass& entry, int depth) {
    QList<TSNode> nested;
    for (TSNode statement : py::namedChildren(body)) {
        if (py::is(statement, "decorated_definition")) {
            statement = py::field(statement, "definition");
        }
        if (py::is(statement, "function_definition")) {
            addMember(entry.methods, methodLabel(reader.text, statement));
            if (py::textOf(reader.text, py::field(statement, "name")) == QLatin1String("__init__")) {
                readInstanceFields(reader.text, statement, entry.fields);
            }
        } else if (py::is(statement, "class_definition")) {
            nested.append(statement);
        } else if (py::is(statement, "expression_statement")) {
            const TSNode assignment = ts_node_named_child(statement, 0);
            const TSNode target = py::field(assignment, "left");
            if (py::is(assignment, "assignment") && py::is(target, "identifier")) {
                addMember(entry.fields, py::textOf(reader.text, target));
            }
        }
    }
    const QString outer = entry.name;
    reader.classes.append(std::move(entry));
    for (const TSNode inner : std::as_const(nested)) {
        readClass(reader, inner, outer, depth + 1);
    }
}

void readClass(Reader& reader, TSNode cls, const QString& outer, int depth) {
    const TSNode name = py::field(cls, "name");
    if (depth > kMaxDepth || reader.classes.size() >= kMaxClasses || !py::is(name, "identifier")) {
        return;
    }
    DiagramClass entry;
    const QString simple = py::textOf(reader.text, name);
    entry.name = outer.isEmpty() ? simple : outer + u'.' + simple;
    entry.file = reader.file;
    const TSPoint point = ts_node_start_point(name);
    entry.line = static_cast<int>(point.row);
    entry.column = static_cast<int>(point.column) / py::kBytesPerUnit;
    entry.bases = basesOf(reader.text, cls);
    readBody(reader, py::field(cls, "body"), entry, depth);
}

// 模組層與 if／try 等區塊裡的類別；函式裡定義的類別不列出
// Classes at module level and inside blocks such as if or try. Classes defined inside functions are omitted.
void walkModule(Reader& reader, TSNode node, int depth) {
    if (depth > kMaxDepth) {
        return;
    }
    for (TSNode child : py::namedChildren(node)) {
        if (py::is(child, "decorated_definition")) {
            child = py::field(child, "definition");
        }
        if (py::is(child, "class_definition")) {
            readClass(reader, child, {}, depth);
        } else if (!py::is(child, "function_definition")) {
            walkModule(reader, child, depth + 1);
        }
    }
}

int findParent(const ClassDiagram& diagram, const QHash<QString, QList<int>>& byName, int child, const QString& base) {
    const auto candidates = byName.value(base.section(u'.', -1));
    for (const int candidate : candidates) {
        if (candidate != child && diagram.classes.at(candidate).file == diagram.classes.at(child).file) {
            return candidate;
        }
    }
    for (const int candidate : candidates) {
        if (candidate != child) {
            return candidate;
        }
    }
    return -1;
}

void resolveBases(ClassDiagram& diagram) {
    QHash<QString, QList<int>> byName;
    for (int i = 0; i < diagram.classes.size(); ++i) {
        byName[diagram.classes.at(i).name.section(u'.', -1)].append(i);
    }
    QHash<QString, int> external;
    const int count = static_cast<int>(diagram.classes.size());
    for (int child = 0; child < count; ++child) {
        const QStringList bases = diagram.classes.at(child).bases;
        for (const QString& base : bases) {
            int parent = findParent(diagram, byName, child, base);
            if (parent < 0 && !external.contains(base) && external.size() < kMaxExternal) {
                external.insert(base, static_cast<int>(diagram.classes.size()));
                diagram.classes.append(DiagramClass{base, {}, 0, 0, {}, {}, {}});
            }
            parent = parent < 0 ? external.value(base, -1) : parent;
            if (parent >= 0 && !diagram.edges.contains(std::pair{child, parent})) {
                diagram.edges.append({child, parent});
            }
        }
    }
}

// 最長路徑分層；最多 count 輪，循環繼承也會停 / Longest-path layering, at most count rounds, so cycles stop too.
QList<int> longestPathLayers(const ClassDiagram& diagram) {
    const int count = static_cast<int>(diagram.classes.size());
    QList<int> layer(count, 0);
    for (int round = 0; round < count; ++round) {
        bool changed = false;
        for (const auto& [child, parent] : diagram.edges) {
            if (layer[child] <= layer[parent] && layer[parent] + 1 < count) {
                layer[child] = layer[parent] + 1;
                changed = true;
            }
        }
        if (!changed) {
            break;
        }
    }
    return layer;
}

// 依上層父類別的平均位置排序（重心法），沒有父類別的排前面、再依名稱
// Order by the mean position of parents in upper layers (barycenter); classes without parents first, then by name.
void orderLayer(const ClassDiagram& diagram, const QList<int>& layer, QList<double>& position, QList<int>& row) {
    QHash<int, double> key;
    for (const int id : std::as_const(row)) {
        double sum = 0;
        int parents = 0;
        for (const auto& [child, parent] : diagram.edges) {
            if (child == id && layer[parent] < layer[id]) {
                sum += position[parent];
                ++parents;
            }
        }
        key.insert(id, parents > 0 ? sum / parents : -1);
    }
    std::stable_sort(row.begin(), row.end(), [&](int left, int right) {
        if (key.value(left) != key.value(right)) {
            return key.value(left) < key.value(right);
        }
        return diagram.classes.at(left).name.compare(diagram.classes.at(right).name, Qt::CaseInsensitive) < 0;
    });
    for (int i = 0; i < row.size(); ++i) {
        position[row[i]] = i;
    }
}

// 匯入可能指到的模組檔名：import a.b 的 a 與 b；from .a import b 的 a 與 b（b 也可能是子模組）
// The module file names an import may refer to: a and b for import a.b; a and b for from .a import b,
// since b may be a submodule.
void addImportNames(const QString& text, TSNode statement, QSet<QString>& names) {
    const auto addDotted = [&names](const QString& dotted) {
        // 相對匯入去掉開頭的點；只有點時（from . import x）由 x 自己代表模組
        // Relative imports drop their leading dots. Dots alone (from . import x) leave x to name the module.
        QString bare = QString(dotted).remove(u' ');
        qsizetype start = 0;
        while (start < bare.size() && bare.at(start) == u'.') {
            ++start;
        }
        bare = bare.mid(start);
        if (!bare.isEmpty()) {
            names.insert(bare.section(u'.', 0, 0));
            names.insert(bare.section(u'.', -1));
        }
    };
    for (TSNode child : py::namedChildren(statement)) {
        if (py::is(child, "aliased_import")) {
            child = py::field(child, "name");
        }
        if (py::is(child, "dotted_name") || py::is(child, "relative_import")) {
            addDotted(py::textOf(text, child));
        }
    }
}

DiagramClass readModuleBox(const QString& text, const QString& path, QSet<QString>& imports) {
    DiagramClass box;
    box.name = QFileInfo(path).completeBaseName();
    box.file = path;
    const PythonTree tree = text.size() <= kMaxFileChars ? parsePython(text) : PythonTree();
    if (!tree) {
        return box;
    }
    const TSNode root = ts_tree_root_node(tree.get());
    for (TSNode statement : py::namedChildren(root)) {
        if (py::is(statement, "decorated_definition")) {
            statement = py::field(statement, "definition");
        }
        const QString name = py::textOf(text, py::field(statement, "name"));
        if (py::is(statement, "class_definition")) {
            addMember(box.fields, name);
        } else if (py::is(statement, "function_definition")) {
            addMember(box.methods, name + QStringLiteral("()"));
        }
    }
    for (const char* type : {"import_statement", "import_from_statement"}) {
        for (const TSNode statement : py::descendants(root, type)) {
            addImportNames(text, statement, imports);
        }
    }
    return box;
}

// 只留下 focus 與直接相連的模組，並重新編號 / Keep focus and its direct neighbours, renumbering them.
void keepNeighbourhood(ClassDiagram& diagram, int focus) {
    QList<int> kept{focus};
    for (const auto& [from, to] : std::as_const(diagram.edges)) {
        const int other = from == focus ? to : to == focus ? from : -1;
        if (other >= 0 && !kept.contains(other)) {
            kept.append(other);
        }
    }
    std::sort(kept.begin(), kept.end());
    ClassDiagram result;
    result.kind = diagram.kind;
    result.limited = diagram.limited;
    for (const int id : std::as_const(kept)) {
        result.classes.append(diagram.classes.at(id));
    }
    for (const auto& [from, to] : std::as_const(diagram.edges)) {
        if (kept.contains(from) && kept.contains(to)) {
            result.edges.append({static_cast<int>(kept.indexOf(from)), static_cast<int>(kept.indexOf(to))});
        }
    }
    diagram = std::move(result);
}

}  // namespace

ClassDiagram pythonModuleDiagram(const QStringList& files, const QString& focus, const QHash<QString, QString>& buffers,
                                 const std::atomic_bool& cancel) {
    ClassDiagram diagram;
    diagram.kind = ClassDiagram::Kind::Modules;
    QList<QSet<QString>> imports;
    QHash<QString, int> byStem;
    int focusIndex = -1;
    for (const QString& path : files) {
        if (cancel.load(std::memory_order_relaxed)) {
            return {};
        }
        if (!path.endsWith(QLatin1String(".py"), Qt::CaseInsensitive) && !path.endsWith(QLatin1String(".pyi"), Qt::CaseInsensitive)) {
            continue;
        }
        if (diagram.classes.size() >= kMaxClasses) {
            diagram.limited = true;
            break;
        }
        QSet<QString> names;
        diagram.classes.append(readModuleBox(navigationText(path, buffers), path, names));
        imports.append(std::move(names));
        const int index = static_cast<int>(diagram.classes.size() - 1);
        byStem.insert(diagram.classes.last().name, index);
        focusIndex = pathKey(path) == pathKey(focus) ? index : focusIndex;
    }
    for (int from = 0; from < imports.size(); ++from) {
        for (const QString& name : std::as_const(imports[from])) {
            const int to = byStem.value(name, -1);
            if (to >= 0 && to != from && !diagram.edges.contains(std::pair{from, to})) {
                diagram.edges.append({from, to});
            }
        }
    }
    std::sort(diagram.edges.begin(), diagram.edges.end());
    if (focusIndex >= 0) {
        keepNeighbourhood(diagram, focusIndex);
    }
    return diagram;
}

ClassDiagram pythonClassDiagram(const QStringList& files, const QHash<QString, QString>& buffers,
                                const std::atomic_bool& cancel) {
    ClassDiagram diagram;
    int scanned = 0;
    for (const QString& path : files) {
        if (cancel.load(std::memory_order_relaxed)) {
            return {};
        }
        if (!path.endsWith(QLatin1String(".py"), Qt::CaseInsensitive) && !path.endsWith(QLatin1String(".pyi"), Qt::CaseInsensitive)) {
            continue;
        }
        if (++scanned > kMaxFiles || diagram.classes.size() >= kMaxClasses) {
            diagram.limited = true;
            break;
        }
        const QString text = navigationText(path, buffers);
        if (text.size() > kMaxFileChars || !text.contains(QLatin1String("class"))) {
            continue;
        }
        const PythonTree tree = parsePython(text);
        Reader reader{text, path, diagram.classes};
        if (tree) {
            walkModule(reader, ts_tree_root_node(tree.get()), 0);
        }
    }
    resolveBases(diagram);
    return diagram;
}

QList<QList<int>> diagramLayers(const ClassDiagram& diagram) {
    const QList<int> layer = longestPathLayers(diagram);
    const int depth = layer.isEmpty() ? 0 : *std::max_element(layer.cbegin(), layer.cend()) + 1;
    QList<QList<int>> layers(depth);
    for (int i = 0; i < layer.size(); ++i) {
        layers[layer[i]].append(i);
    }
    QList<double> position(layer.size(), 0);
    for (auto& row : layers) {
        orderLayer(diagram, layer, position, row);
    }
    layers.removeIf([](const QList<int>& row) { return row.isEmpty(); });
    return layers;
}

}  // namespace je
