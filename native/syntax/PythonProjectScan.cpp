#include "syntax/PythonProjectInternal.h"

#include <QFileInfo>
#include <QSet>

namespace je::py::project {
namespace {

constexpr int kMaxTypes = 12000;
constexpr int kMaxMembers = 40000;
constexpr int kMaxReferences = 24000;

QString absoluteImport(const Source& source, const QString& name) {
    if (!name.startsWith(u'.')) {
        return name;
    }
    auto package = source.module.split(u'.');
    if (QFileInfo(source.path).completeBaseName() != QStringLiteral("__init__")) {
        package.removeLast();
    }
    qsizetype at = 1;
    while (at < name.size() && name.at(at) == u'.' && !package.isEmpty()) {
        ++at;
        package.removeLast();
    }
    if (package.isEmpty()) {
        return {};
    }
    if (at < name.size()) {
        package.append(name.sliced(at));
    }
    return package.join(u'.');
}

}  // namespace

void bindImports(Source& source, TSNode statement, Collector* out, int id) {
    const auto from = field(statement, "module_name");
    const QString prefix = absoluteImport(source, source.label(from));
    if (!isNull(from) && prefix.isEmpty()) {
        return;
    }
    eachChild(statement, [&](TSNode node) {
        if (ts_node_eq(node, from) || (out && out->full())) {
            return;
        }
        const bool alias = is(node, "aliased_import");
        const auto name = alias ? field(node, "name") : node;
        if (!is(name, "dotted_name") && !is(name, "identifier")) {
            return;
        }
        const QString original = source.label(name);
        const QString first = original.section(u'.', 0, 0);
        const QString key = alias ? source.label(field(node, "alias")) : first;
        if (key.isEmpty() || first.isEmpty()) {
            return;
        }
        if (out) {
            out->imports.append({id, qualify(prefix, original), prefix, source.point(name)});
        }
        // import x.y 只在目前範圍綁定 x。別名則代表整個路徑。
        // A plain import x.y binds x in the current scope. An alias binds the full path.
        const auto target = qualify(prefix, alias ? original : first);
        auto& names = out ? source.aliases : source.bindings;
        const bool ambiguous = names.value(key, target) != target;
        names.insert(key, ambiguous ? QString() : target);
    });
}

namespace {

struct Definitions {
    Collector& out;
    const Source& source;

    void assign(int id, TSNode node, bool instance, QSet<QString>& seen) {
        if (!is(node, "assignment") && !is(node, "augmented_assignment")) {
            return;
        }
        TSNode name = field(node, "left");
        if (instance) {
            if (!is(name, "attribute") || source.label(field(name, "object")) != QStringLiteral("self")) {
                return;
            }
            name = field(name, "attribute");
        }
        const auto label = source.label(name);
        if (is(name, "identifier") && !label.isEmpty() && !seen.contains(label)) {
            seen.insert(label);
            ++out.members;
            out.result.classes[id].members.append({PythonMember::Field, label, source.point(name)});
        }
    }

    void readMethod(int id, TSNode body, QSet<QString>& seen, int depth = 0) {
        if (depth >= kMaxDepth) {
            out.result.limited = true;
            return;
        }
        eachChild(body, [&](TSNode node) {
            if (out.full()) {
                return;
            }
            if (is(node, "expression_statement")) {
                assign(id, firstChild(node), true, seen);
            } else if (is(node, "block") || is(node, "if_statement") || is(node, "elif_clause")
                       || is(node, "else_clause") || is(node, "for_statement") || is(node, "while_statement")
                       || is(node, "try_statement") || is(node, "except_clause") || is(node, "finally_clause")
                       || is(node, "with_statement")) {
                readMethod(id, node, seen, depth + 1);
            }
        });
    }

    void readDefinitions(TSNode body, int owner, int depth = 0) {
        const bool inClass = depth > 0;
        QSet<QString> seen;
        eachChild(body, [&](TSNode statement) {
            if (out.full()) {
                return;
            }
            const auto node = is(statement, "decorated_definition") ? field(statement, "definition") : statement;
            const bool nested = is(node, "class_definition");
            if (!nested && !is(node, "function_definition")) {
                if (inClass && is(node, "expression_statement")) {
                    assign(owner, firstChild(node), false, seen);
                }
                return;
            }
            const auto name = field(node, "name");
            const auto label = source.label(name);
            if (label.isEmpty()) {
                return;
            }
            auto& parent = inClass ? out.result.classes[owner] : out.result.modules[owner];
            const auto kind = nested ? PythonMember::Class : inClass ? PythonMember::Method : PythonMember::Function;
            parent.members.append({kind, label, source.point(name)});
            ++out.members;
            if (nested) {
                readClass(node, qualify(parent.name, label), depth + 1);
            } else if (inClass) {
                readMethod(owner, field(node, "body"), seen);
            }
        });
    }

    void readClass(TSNode node, const QString& name, int depth) {
        if (depth > kMaxDepth || name.size() > kMaxName) {
            out.result.limited = true;
            return;
        }
        const int id = static_cast<int>(out.result.classes.size());
        out.result.classes.append({name, source.point(field(node, "name")), {}, {}});
        eachChild(field(node, "superclasses"), [&](TSNode base) {
            if (is(base, "subscript")) {
                base = field(base, "value");
            }
            const auto target = source.resolve(base);
            if (!target.isEmpty() && !out.full()) {
                out.bases.append({id, target, {}, source.point(base)});
            }
        });
        readDefinitions(field(node, "body"), id, depth);
    }
};

}  // namespace

NavigationPoint Source::point(TSNode node) const {
    const auto at = ts_node_start_point(node);
    return {path, static_cast<int>(at.row), static_cast<int>(at.column) / kBytesPerUnit};
}

QString Source::label(TSNode node) const {
    return endOf(node) - startOf(node) <= kMaxName ? textOf(text, node) : QString();
}

QString Source::resolve(TSNode node) const {
    if (!is(node, "identifier") && !is(node, "attribute")) {
        return {};
    }
    const QString raw = label(node);
    const QString head = raw.section(u'.', 0, 0);
    const QString base = bindings.value(head, aliases.value(head, qualify(module, head)));
    return head.isEmpty() || base.isEmpty() ? QString() : base + raw.sliced(head.size());
}

bool Collector::full() const {
    return cancel.load() || result.classes.size() >= kMaxTypes || members >= kMaxMembers
           || imports.size() + bases.size() >= kMaxReferences;
}

void Collector::readModule(Source& source, TSNode root) {
    const int id = static_cast<int>(result.modules.size());
    result.modules.append({source.module, {source.path, 0, 0}, {}, {}});
    eachChild(root, [&](TSNode node) {
        if (is(node, "import_statement") || is(node, "import_from_statement")) {
            bindImports(source, node, this, id);
        }
    });
    Definitions{*this, source}.readDefinitions(root, id);
    routes.collect(source, root, cancel);
}

}  // namespace je::py::project
