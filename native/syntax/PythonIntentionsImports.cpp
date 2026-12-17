// import 的意圖動作：from 與 import 互轉、拿掉別名、相對與絕對匯入互轉。
// Import intentions: from-import and import conversions, alias removal, relative and absolute imports.

#include "syntax/PythonNodes.h"

#include "core/PathReference.h"

#include <QCoreApplication>

namespace je::py {

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("PythonIntentions", text);
}

bool inside(TSNode node, TSNode container) {
    return startOf(node) >= startOf(container) && endOf(node) <= endOf(container);
}

// 檔案裡指向 name 的識別字（略過屬性名、關鍵字引數名、定義名與 import 本身）
// Identifiers in the file that refer to name, skipping attribute names, keyword names, definitions and the import.
QList<TSNode> referencesTo(const Input& in, const QString& name, TSNode statement) {
    QList<TSNode> found;
    for (const TSNode identifier : descendants(in.root, "identifier")) {
        if (inside(identifier, statement) || textOf(in.text, identifier) != name) {
            continue;
        }
        const TSNode parent = ts_node_parent(identifier);
        const bool attributeName = is(parent, "attribute") && ts_node_eq(field(parent, "attribute"), identifier);
        const bool keywordName = is(parent, "keyword_argument") && ts_node_eq(field(parent, "name"), identifier);
        const bool definition = (is(parent, "function_definition") || is(parent, "class_definition"))
                                && ts_node_eq(field(parent, "name"), identifier);
        if (!attributeName && !keywordName && !definition) {
            found.append(identifier);
        }
    }
    return found;
}

Offer fromImportToImport(const Input& in) {
    const TSNode statement = ancestor(in.node, {"import_from_statement"});
    const TSNode module = isNull(statement) ? TSNode{} : field(statement, "module_name");
    if (!is(module, "dotted_name") || !descendants(statement, "wildcard_import").isEmpty()) {
        return std::nullopt;
    }
    const QString moduleName = textOf(in.text, module);
    QList<SourceEdit> edits = {{startOf(statement), endOf(statement), QStringLiteral("import ") + moduleName}};
    for (const TSNode name : namedChildren(statement)) {
        if (ts_node_eq(name, module) || is(name, "comment")) {
            continue;
        }
        const bool aliased = is(name, "aliased_import");
        const QString imported = textOf(in.text, aliased ? field(name, "name") : name);
        const QString local = aliased ? textOf(in.text, field(name, "alias")) : imported;
        for (const TSNode reference : referencesTo(in, local, statement)) {
            edits.append({startOf(reference), endOf(reference), moduleName + u'.' + imported});
        }
    }
    return offer("ImportFromToImport", tr("Convert to 'import %1'").arg(moduleName), edits);
}

Offer importToFromImport(const Input& in) {
    const TSNode statement = ancestor(in.node, {"import_statement"});
    if (isNull(statement) || ts_node_named_child_count(statement) != 1) {
        return std::nullopt;
    }
    const TSNode imported = ts_node_named_child(statement, 0);
    const bool aliased = is(imported, "aliased_import");
    const QString moduleName = textOf(in.text, aliased ? field(imported, "name") : imported);
    const QString local = aliased ? textOf(in.text, field(imported, "alias")) : moduleName;
    QList<SourceEdit> edits;
    QStringList names;
    for (const TSNode attribute : descendants(in.root, "attribute")) {
        if (textOf(in.text, field(attribute, "object")) != local || inside(attribute, statement)) {
            continue;
        }
        const QString name = textOf(in.text, field(attribute, "attribute"));
        if (!names.contains(name)) {
            names.append(name);
        }
        edits.append({startOf(attribute), endOf(attribute), name});
    }
    if (names.isEmpty()) {
        return std::nullopt;
    }
    edits.append({startOf(statement), endOf(statement),
                  QStringLiteral("from ") + moduleName + QStringLiteral(" import ") + names.join(QStringLiteral(", "))});
    return offer("ImportToImportFrom", tr("Convert to 'from %1 import ...'").arg(moduleName), edits);
}

Offer removeAlias(const Input& in) {
    const TSNode alias = ancestor(in.node, {"aliased_import"});
    const TSNode statement = isNull(alias) ? TSNode{} : ts_node_parent(alias);
    if (isNull(alias) || isNull(statement)) {
        return std::nullopt;
    }
    const QString name = textOf(in.text, field(alias, "name"));
    QList<SourceEdit> edits = {{startOf(alias), endOf(alias), name}};
    for (const TSNode reference : referencesTo(in, textOf(in.text, field(alias, "alias")), statement)) {
        edits.append({startOf(reference), endOf(reference), name});
    }
    return offer("ImportToggleAlias", tr("Remove alias"), edits);
}

// 目前檔案所在的套件，例如 pkg/sub/mod.py → pkg.sub / The package of the current file.
QStringList currentPackage(const IntentionContext& context) {
    if (context.filePath.isEmpty() || context.projectRoot.isEmpty()) {
        return {};
    }
    QStringList parts = pythonModuleName(context.projectRoot, context.filePath).split(u'.', Qt::SkipEmptyParts);
    if (!context.filePath.endsWith(QStringLiteral("__init__.py")) && !parts.isEmpty()) {
        parts.removeLast();
    }
    return parts;
}

Offer relativeToAbsolute(const Input& in) {
    const TSNode statement = ancestor(in.node, {"import_from_statement"});
    const TSNode module = isNull(statement) ? TSNode{} : field(statement, "module_name");
    const QStringList package = currentPackage(in.context);
    if (!is(module, "relative_import") || package.isEmpty()) {
        return std::nullopt;
    }
    const QString relative = textOf(in.text, module);
    qsizetype level = 0;
    while (level < relative.size() && relative[level] == u'.') {
        ++level;
    }
    if (level - 1 > package.size()) {
        return std::nullopt;
    }
    QStringList absolute = package.mid(0, package.size() - (level - 1));
    const QString rest = relative.mid(level);
    if (!rest.isEmpty()) {
        absolute.append(rest);
    }
    if (absolute.isEmpty()) {
        return std::nullopt;
    }
    return offer("PyRelativeToAbsoluteImport", tr("Convert to absolute import"),
                 {{startOf(module), endOf(module), absolute.join(u'.')}});
}

Offer absoluteToRelative(const Input& in) {
    const TSNode statement = ancestor(in.node, {"import_from_statement"});
    const TSNode module = isNull(statement) ? TSNode{} : field(statement, "module_name");
    const QStringList package = currentPackage(in.context);
    const QStringList target = is(module, "dotted_name") ? textOf(in.text, module).split(u'.') : QStringList();
    // 只對同一個頂層套件裡的模組提供，第三方套件不能變成相對匯入
    // Offered only within the same top-level package; third-party modules cannot become relative.
    if (package.isEmpty() || target.isEmpty() || target.first() != package.first()) {
        return std::nullopt;
    }
    qsizetype common = 0;
    while (common < package.size() && common < target.size() && package[common] == target[common]) {
        ++common;
    }
    const QString dots(package.size() - common + 1, u'.');
    return offer("PyAbsoluteToRelativeImport", tr("Convert to relative import"),
                 {{startOf(module), endOf(module), dots + target.mid(common).join(u'.')}});
}

}  // namespace

QList<Offer> importIntentions(const Input& in) {
    return {fromImportToImport(in), importToFromImport(in), removeAlias(in), relativeToAbsolute(in), absoluteToRelative(in)};
}

}  // namespace je::py
