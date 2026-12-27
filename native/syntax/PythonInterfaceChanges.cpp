#include "syntax/PythonInterfaceChanges.h"

#include "syntax/SyntaxTree.h"

#include <QCoreApplication>
#include <QMap>
#include <QSet>

#include <tree_sitter/api.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace je {
namespace {

constexpr qsizetype kFiles = 256;
constexpr qsizetype kBytes = 256 * 1024;
constexpr qsizetype kChars = 12 * 1024 * 1024;
constexpr qsizetype kRows = 1000;
constexpr qsizetype kNodes = 50000;
constexpr qsizetype kParams = 128;
using Token = std::shared_ptr<std::atomic_bool>;

QString tr(const char* text) {
    return QCoreApplication::translate("PythonInterfaceChanges", text);
}

struct Parameter {
    enum Kind { Normal, Positional, Keyword, Rest, Keywords } kind = Normal;
    QString name, text;
    bool required = true;

    QString label(qsizetype index) const {
        QString value = QString::number(index + 1) + u' ' + text;
        if (kind == Positional) {
            value += tr(" (positional only)");
        } else if (kind == Keyword) {
            value += tr(" (keyword only)");
        }
        return required ? value + tr(" (required)") : value;
    }
};

struct Definition {
    QString signature;
    OverlapRange range;
    QList<Parameter> parameters;
    bool uncertain = false;
};

struct Call {
    QString target, text, local, binding;
    int line = 0;
    int positional = 0;
    QStringList keywords;
    bool uncertain = false;
};

struct Module {
    QMap<QString, Definition> functions;
    QHash<QString, QString> imports;
    QHash<QString, OverlapRange> importSites;
    QSet<QString> shadowed;
    QList<Call> calls;
    bool dynamic = false;
    QString error;
};

bool is(TSNode node, const char* type) {
    return !ts_node_is_null(node) && std::strcmp(ts_node_type(node), type) == 0;
}

TSNode field(TSNode node, const char* name) {
    return ts_node_is_null(node) ? TSNode{} : ts_node_child_by_field_name(node, name, static_cast<uint32_t>(std::strlen(name)));
}

QString fragment(const QString& text, TSNode node) {
    if (ts_node_is_null(node)) {
        return {};
    }
    const auto start = ts_node_start_byte(node) / 2;
    return text.mid(start, ts_node_end_byte(node) / 2 - start);
}

int lineOf(TSNode node) {
    return static_cast<int>(ts_node_start_point(node).row) + 1;
}

void readParameters(const QString& text, TSNode list, Definition& def) {
    bool keyword = false;
    if (ts_node_named_child_count(list) > kParams) {
        def.uncertain = true;
        return;
    }
    for (uint32_t i = 0; i < ts_node_named_child_count(list); ++i) {
        auto node = ts_node_named_child(list, i);
        if (is(node, "comment")) {
            continue;
        }
        const QString raw = fragment(text, node);
        if (raw == "/") {
            for (auto& p : def.parameters) {
                p.kind = Parameter::Positional;
            }
            continue;
        }
        if (raw == "*") {
            keyword = true;
            continue;
        }
        Parameter p;
        p.text = raw;
        p.kind = keyword ? Parameter::Keyword : Parameter::Normal;
        p.required = ts_node_is_null(field(node, "value"));
        if (is(node, "typed_parameter")) {
            node = ts_node_named_child(node, 0);
        }
        if (is(node, "list_splat_pattern") || is(node, "dictionary_splat_pattern")) {
            p.kind = is(node, "list_splat_pattern") ? Parameter::Rest : Parameter::Keywords;
            p.required = false;
            keyword = true;
            node = ts_node_named_child(node, 0);
        }
        p.name = fragment(text, is(node, "identifier") ? node : field(node, "name"));
        def.uncertain |= p.name.isEmpty();
        def.parameters.append(p);
    }
}

void readDefinition(Module& module, const QString& text, TSNode statement, TSNode node) {
    const auto name = fragment(text, field(node, "name"));
    const int first = lineOf(statement) - 1;
    Definition def;
    def.range = {first, static_cast<int>(ts_node_end_point(statement).row) - first + 1, fragment(text, statement)};
    def.uncertain = module.functions.contains(name) || is(statement, "decorated_definition");
    const auto body = field(node, "body");
    def.signature = def.range.text.left((ts_node_start_byte(body) - ts_node_start_byte(statement)) / 2).trimmed();
    readParameters(text, field(node, "parameters"), def);
    module.functions.insert(name, def);
}

void readImport(Module& module, const QString& text, TSNode statement, const QString& package) {
    const auto from = field(statement, "module_name");
    const OverlapRange site{lineOf(statement) - 1, 1, fragment(text, statement)};
    auto prefix = fragment(text, from);
    if (prefix.startsWith(u'.')) {
        qsizetype dots = 1;
        while (dots < prefix.size() && prefix.at(dots) == u'.') {
            ++dots;
        }
        auto parts = package.split(u'.', Qt::SkipEmptyParts);
        if (parts.size() < dots) {
            module.dynamic = true;
            return;
        }
        parts.resize(parts.size() - dots + 1);
        prefix = parts.join(u'.') + (dots == prefix.size() ? QString() : u'.' + prefix.mid(dots));
    }
    for (uint32_t i = 0; i < ts_node_named_child_count(statement); ++i) {
        const auto node = ts_node_named_child(statement, i);
        if (ts_node_eq(node, from) || is(node, "comment")) {
            continue;
        }
        const bool alias = is(node, "aliased_import");
        const auto name = fragment(text, alias ? field(node, "name") : node);
        const auto local = alias ? fragment(text, field(node, "alias")) : name.section(u'.', 0, 0);
        if (module.imports.contains(local)) {
            module.shadowed.insert(local);
        }
        module.imports.insert(local, prefix.isEmpty() ? (alias ? name : local) : prefix + u'.' + name);
        module.importSites.insert(local, site);
    }
}

void readCall(Module& module, const QString& text, TSNode node) {
    const auto function = field(node, "function");
    const auto name = fragment(text, function);
    if (name == "exec" || name == "eval" || name == "__import__" || name == "getattr" || name == "setattr"
        || name.endsWith(".import_module") || name == "import_module" || name == "globals") {
        module.dynamic = true;
    }
    Call call;
    call.local = name.section(u'.', 0, 0);
    if (!module.imports.contains(call.local)) {
        return;
    }
    call.target = module.imports.value(call.local) + name.mid(call.local.size());
    call.text = fragment(text, node);
    call.line = lineOf(node);
    const auto site = module.importSites.value(call.local);
    call.binding = site.text;
    call.uncertain = site.start + 1 >= call.line;
    const auto args = field(node, "arguments");
    if (!is(args, "argument_list") || ts_node_named_child_count(args) > kParams) {
        call.uncertain = true;
    } else {
        for (uint32_t i = 0; i < ts_node_named_child_count(args); ++i) {
            const auto arg = ts_node_named_child(args, i);
            if (is(arg, "keyword_argument")) {
                const auto key = fragment(text, field(arg, "name"));
                call.uncertain |= call.keywords.contains(key);
                call.keywords.append(key);
            } else if (is(arg, "list_splat") || is(arg, "dictionary_splat")) {
                call.uncertain = true;
            } else if (!is(arg, "comment")) {
                ++call.positional;
            }
        }
    }
    module.calls.append(call);
}

bool binding(TSNode node, TSNode parent) {
    if (is(parent, "assignment") || is(parent, "augmented_assignment") || is(parent, "for_statement")
        || is(parent, "for_in_clause")) {
        return ts_node_eq(node, field(parent, "left"));
    }
    return is(node, "parameters") || is(node, "lambda_parameters") || is(node, "as_pattern_target")
        || is(node, "case_pattern") || is(node, "named_expression") || is(node, "delete_statement")
        || ((is(parent, "class_definition") || is(parent, "function_definition")) && ts_node_eq(node, field(parent, "name")));
}

void inspectNodes(Module& module, const QString& text, TSNode root, const Token& token) {
    struct Visit {
        TSNode node;
        bool bound;
    };
    QList<Visit> stack{{root, false}};
    qsizetype remaining = kNodes;
    qsizetype chars = kChars;
    while (!stack.isEmpty()) {
        const auto [node, bound] = stack.takeLast();
        const auto parent = ts_node_parent(node);
        const bool direct = is(parent, "module");
        const bool importing = is(node, "import_statement") || is(node, "import_from_statement");
        if (--remaining < 0 || chars < 0 || module.calls.size() >= kRows || (token && token->load())) {
            module.error = tr("Analysis limit reached");
            return;
        }
        if (importing && direct) {
            module.dynamic |= fragment(text, node).contains(u'*');
            continue;
        }
        if (importing) {
            module.dynamic = true;
        }
        if (is(node, "call")) {
            chars -= (ts_node_end_byte(node) - ts_node_start_byte(node)) / 2;
            readCall(module, text, node);
        } else if (bound && is(node, "identifier")) {
            module.shadowed.insert(fragment(text, node));
        } else if (is(node, "function_definition") && !direct && !is(parent, "decorated_definition")
                   && !is(ts_node_parent(parent), "class_definition") && !is(ts_node_parent(parent), "function_definition")) {
            module.dynamic = true;
        }
        for (uint32_t i = ts_node_named_child_count(node); i > 0; --i) {
            const auto child = ts_node_named_child(node, i - 1);
            const bool declaration = direct && is(node, "function_definition");
            stack.append(Visit{child, bound || importing || (!declaration && binding(child, node)) || is(child, "parameters")});
        }
    }
}

Module parse(const QString& text, const QString& path, const Token& token) {
    Module module;
    if (text.isEmpty()) {
        return module;
    }
    std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(), &ts_parser_delete);
    const auto* grammar = grammarFor(QStringLiteral("python"));
    if (!parser || !grammar || !ts_parser_set_language(parser.get(), grammar)) {
        module.error = tr("Parser unavailable");
        return module;
    }
    std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree(
        ts_parser_parse_string_encoding(parser.get(), nullptr, reinterpret_cast<const char*>(text.utf16()),
                                        static_cast<uint32_t>(text.size() * 2), TSInputEncodingUTF16LE),
        &ts_tree_delete);
    if (!tree || ts_node_has_error(ts_tree_root_node(tree.get()))) {
        module.error = tr("Syntax error");
        return module;
    }
    const auto root = ts_tree_root_node(tree.get());
    const auto package = path.contains(u'/') ? path.section(u'/', 0, -2).replace(u'/', u'.') : QString();
    for (uint32_t i = 0; i < ts_node_named_child_count(root); ++i) {
        const auto statement = ts_node_named_child(root, i);
        const auto node = is(statement, "decorated_definition") ? field(statement, "definition") : statement;
        if (is(node, "function_definition")) {
            readDefinition(module, text, statement, node);
        } else if (is(node, "import_statement") || is(node, "import_from_statement")) {
            readImport(module, text, node, package);
        }
    }
    inspectNodes(module, text, root, token);
    for (auto it = module.functions.begin(); it != module.functions.end(); ++it) {
        it->uncertain |= module.dynamic || module.shadowed.contains(it.key()) || module.imports.contains(it.key());
    }
    for (auto& call : module.calls) {
        call.uncertain |= module.dynamic || module.shadowed.contains(call.local) || module.functions.contains(call.local);
    }
    return module;
}

QString arguments(const Definition& def, const Call& call) {
    if (def.uncertain || call.uncertain) {
        return tr("Review manually. Binding or arguments are uncertain.");
    }
    if (def.range.count == 0) {
        return tr("Definition removed");
    }
    QStringList reasons;
    auto keys = call.keywords;
    int remaining = call.positional;
    bool extras = false;
    for (const auto& p : def.parameters) {
        if (p.kind == Parameter::Rest) {
            remaining = 0;
        } else if (p.kind == Parameter::Keywords) {
            extras = true;
        } else if (p.kind != Parameter::Keyword && remaining > 0) {
            --remaining;
            if (p.kind == Parameter::Normal && keys.removeOne(p.name)) {
                reasons << tr("Duplicate argument %1").arg(p.name);
            }
        } else if (p.kind == Parameter::Positional || !keys.removeOne(p.name)) {
            if (p.required) {
                reasons << tr("Missing argument %1").arg(p.name);
            }
        }
    }
    if (remaining) {
        reasons << tr("Too many positional arguments");
    }
    if (!extras) {
        for (const auto& key : keys) {
            const bool positional = std::any_of(def.parameters.cbegin(), def.parameters.cend(), [&](const Parameter& p) {
                return p.name == key && p.kind == Parameter::Positional;
            });
            reasons << (positional ? tr("%1 is positional only") : tr("Unexpected keyword %1")).arg(key);
        }
    }
    return reasons.join(QStringLiteral(" · "));
}

struct Source {
    bool right;
    QString path, module;
    Module before, after, integrated;
    bool hasDestination;
};

void addChanges(PythonInterfaces& result, const Source& source) {
    auto names = source.before.functions.keys() + source.after.functions.keys();
    names.removeDuplicates();
    for (const auto& name : names) {
        const auto old = source.before.functions.value(name);
        const auto now = source.after.functions.value(name);
        if (old.range.text == now.range.text) {
            continue;
        }
        if (result.changes.size() >= kRows) {
            result.skipped << source.path + u' ' + tr("Analysis limit reached");
            return;
        }
        auto label = !old.range.count ? tr("Added") : !now.range.count ? tr("Removed")
            : old.signature != now.signature ? tr("Signature changed") : tr("Body only");
        if (old.uncertain || now.uncertain) {
            label += QStringLiteral(" · ") + tr("Decorator, dynamic or ambiguous binding");
        }
        InterfaceChange change{source.right, source.path, source.module + u'.' + name, label, old.range, now.range};
        for (qsizetype i = 0; i < std::max(old.parameters.size(), now.parameters.size()); ++i) {
            const auto left = i < old.parameters.size() ? old.parameters.at(i).label(i) : QStringLiteral("−");
            const auto right = i < now.parameters.size() ? now.parameters.at(i).label(i) : QStringLiteral("−");
            if (left != right) {
                change.parameters << left + QStringLiteral(" → ") + right;
            }
        }
        result.changes.append(change);
    }
}

void checkTarget(InterfaceCall& row, const Source& def, const Source& caller) {
    if (!caller.hasDestination) {
        return;
    }
    row.integratedReason = tr("No unique match in destination");
    const auto name = row.issue.name.section(u'.', -1);
    if (!def.hasDestination || !def.integrated.functions.contains(name)) {
        return;
    }
    const Call* match = nullptr;
    for (const auto& call : caller.integrated.calls) {
        if (call.target == row.issue.name) {
            if (match) {
                return;
            }
            match = &call;
        }
    }
    if (match) {
        row.integratedLine = match->line;
        const auto api = def.integrated.functions.value(name);
        row.integratedExpression = def.path + u':' + QString::number(api.range.start + 1) + u'\n' + api.signature
            + u'\n' + caller.path + u':' + QString::number(match->line) + u'\n' + match->text;
        const auto problem = arguments(api, *match);
        row.integratedReason = problem.isEmpty() ? tr("No argument issue found. Verify manually.") : problem;
    }
}

void addCalls(PythonInterfaces& result, const QList<Source>& sources, const Source& caller,
              const QHash<QString, qsizetype>& changes, const QHash<QString, qsizetype>& modules) {
    QHash<QString, int> existing;
    for (const auto& call : caller.before.calls) {
        ++existing[call.target + QChar::Null + call.text];
    }
    for (const auto& call : caller.after.calls) {
        if (existing[call.target + QChar::Null + call.text]-- > 0 || !changes.contains(call.target)) {
            continue;
        }
        if (result.calls.size() >= kRows) {
            result.skipped << caller.path + u' ' + tr("Analysis limit reached");
            return;
        }
        const auto index = changes.value(call.target);
        const auto& change = result.changes.at(index);
        const auto& source = sources.at(modules.value(call.target.section(u'.', 0, -2)));
        const auto name = call.target.section(u'.', -1);
        const auto old = source.before.functions.value(name);
        auto now = source.after.functions.value(name);
        if (old.signature == now.signature) {
            continue;
        }
        now.uncertain |= old.uncertain || source.after.dynamic || source.after.shadowed.contains(name)
            || source.after.imports.contains(name);
        auto problem = arguments(now, call);
        if (problem.isEmpty()) {
            problem = tr("Signature changed. Verify argument mapping.");
        }
        const auto line = (now.range.count ? now.range.start : old.range.start) + 1;
        InterfaceIssue issue{source.right, source.path, caller.path, change.name, problem, line, call.line,
                             call.uncertain || now.uncertain};
        InterfaceCall row{issue, index, call.text};
        row.importText = call.binding;
        checkTarget(row, source, caller);
        result.calls.append(row);
    }
}

void inspectFile(PythonInterfaces& result, QList<Source>& sources, const InterfaceFile& file, const Token& token) {
    auto module = file.path.chopped(3).replace(u'/', u'.');
    if (module.endsWith(".__init__")) {
        module.chop(QStringLiteral(".__init__").size());
    }
    Source source{file.right, file.path, module, parse(file.ancestor, file.path, token),
                  parse(file.current, file.path, token), {}, file.integrated.has_value()};
    const auto prefix = (file.right ? QStringLiteral("B · ") : QStringLiteral("A · ")) + file.path + u' ';
    if (!source.before.error.isEmpty() || !source.after.error.isEmpty()) {
        result.skipped << prefix + (source.before.error.isEmpty() ? source.after.error : source.before.error);
        return;
    }
    if (source.before.dynamic || source.after.dynamic) {
        result.skipped << prefix + tr("Dynamic definitions, imports or reflection need manual review");
    }
    if (file.integrated) {
        source.integrated = parse(*file.integrated, file.path, token);
        if (!source.integrated.error.isEmpty()) {
            result.skipped << tr("Destination") + u' ' + prefix + source.integrated.error;
            source.integrated = {};
        }
    }
    addChanges(result, source);
    sources.append(std::move(source));
}

using Blobs = QHash<QByteArray, QByteArray>;

bool decode(const Blobs& blobs, const QByteArray& key, QString& text) {
    if (key.isEmpty()) {
        return true;
    }
    if (!blobs.contains(key)) {
        return false;
    }
    text = QString::fromUtf8(blobs.value(key));
    return !text.contains(QChar::Null) && !text.contains(QChar::ReplacementCharacter);
}

void readSide(QList<InterfaceFile>& files, QStringList& skipped, const WorktreeComparison& pair, bool right,
              const QList<IntegrationSelection>& selected, const IntegrationCheck& target) {
    const auto& version = right ? pair.right : pair.left;
    QList<QByteArray> keys, destination;
    QMap<qsizetype, TreeChange> changes;
    for (qsizetype i = 0; i < selected.size(); ++i) {
        const auto selection = selected.at(i);
        if (selection.right != right) {
            continue;
        }
        const auto row = pair.rows.value(selection.row);
        const auto file = (right ? row.right : row.left).value_or(TreeChange{});
        if (row.ambiguous || file.binary || file.isLink() || file.isSubmodule() || file.kind == TreeChange::Kind::Renamed
            || !file.path.endsWith(".py") || (file.oldBlob.isEmpty() && file.kind != TreeChange::Kind::Added)
            || (file.newBlob.isEmpty() && file.kind != TreeChange::Kind::Deleted)) {
            skipped << file.path + u' ' + tr("No unique plain Python file or ancestor");
            continue;
        }
        changes.insert(i, file);
        keys << file.oldBlob << file.newBlob;
        if (!target.files.isEmpty()) {
            destination << target.files.at(i).back().newBlob;
        }
    }
    const auto blobs = readBlobs(version.store, keys, kBytes);
    const auto integrated = readBlobs(target.versions.back().store, destination, kBytes);
    for (auto it = changes.cbegin(); it != changes.cend(); ++it) {
        InterfaceFile file{right, it->path};
        if (!decode(blobs, it->oldBlob, file.ancestor) || !decode(blobs, it->newBlob, file.current)) {
            skipped << it->path + u' ' + tr("Unavailable, non-UTF-8 or over 256 KiB");
            continue;
        }
        if (!target.files.isEmpty()) {
            const auto& entry = target.files.at(it.key()).back();
            if (entry.isLink() || entry.isSubmodule() || !decode(integrated, entry.newBlob, file.integrated.emplace())) {
                skipped << tr("Destination") + u' ' + it->path + u' ' + tr("Unavailable, non-UTF-8 or over 256 KiB");
                file.integrated = QString();
            }
        }
        files.append(file);
    }
}

}  // namespace

PythonInterfaces pythonInterfaceChanges(const QList<InterfaceFile>& files, const Token& cancelled) {
    PythonInterfaces result;
    QList<Source> sources;
    qsizetype chars = kChars;
    for (const auto& file : files) {
        if (cancelled && cancelled->load()) {
            return {};
        }
        chars -= file.current.size() + file.ancestor.size() + (file.integrated ? file.integrated->size() : 0);
        if (sources.size() >= kFiles || chars < 0 || !file.path.endsWith(".py")) {
            result.skipped << file.path + u' ' + tr("Analysis limit reached");
            continue;
        }
        inspectFile(result, sources, file, cancelled);
    }
    for (const bool right : {false, true}) {
        QHash<QString, qsizetype> modules, changes;
        for (qsizetype i = 0; i < sources.size(); ++i) {
            const auto& source = sources.at(i);
            if (source.right == right) {
                modules.insert(source.module, modules.contains(source.module) ? -1 : i);
            }
        }
        for (qsizetype i = 0; i < result.changes.size(); ++i) {
            const auto& change = result.changes.at(i);
            if (change.right == right) {
                if (modules.value(change.name.section(u'.', 0, -2), -1) < 0) {
                    result.skipped << change.name + u' ' + tr("Decorator, dynamic or ambiguous binding");
                } else {
                    changes.insert(change.name, i);
                }
            }
        }
        for (const auto& source : std::as_const(sources)) {
            if (cancelled && cancelled->load()) {
                return {};
            }
            if (source.right != right) {
                addCalls(result, sources, source, changes, modules);
            }
        }
    }
    return result;
}

PythonInterfaces inspectPythonInterfaces(WorktreeComparison pair, const QList<IntegrationSelection>& selected,
                                         const QString& destination, const QString& checkpoints, const Token& cancelled) {
    PythonInterfaces result;
    if (selected.size() > kFiles || pair.base.isEmpty()) {
        result.skipped << tr("Select up to 256 files with a common ancestor");
        return result;
    }
    IntegrationCheck target;
    if (!destination.isEmpty()) {
        target = checkIntegration(pair, selected, destination, checkpoints, {}, cancelled);
        if (!target.error.isEmpty() || target.files.size() != selected.size() || target.report.leftTree != pair.left.tree
            || target.report.rightTree != pair.right.tree || target.report.roots.front() != pair.left.source
            || target.report.roots.at(1) != pair.right.source) {
            result.skipped << (target.error.isEmpty() ? tr("A worktree changed during comparison. Refresh to try again.") : target.error);
            return result;
        }
    }
    pair.left.store.git.cancelled = cancelled;
    pair.right.store.git.cancelled = cancelled;
    QList<InterfaceFile> files;
    QStringList skipped;
    for (const bool right : {false, true}) {
        readSide(files, skipped, pair, right, selected, target);
    }
    result = pythonInterfaceChanges(files, cancelled);
    result.skipped.append(skipped);
    if (!destination.isEmpty()) {
        result.destination = target.report;
    }
    return result;
}

}  // namespace je
