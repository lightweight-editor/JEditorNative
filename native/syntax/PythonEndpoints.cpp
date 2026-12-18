#include "syntax/PythonEndpoints.h"

#include "core/NavigationPreview.h"
#include "syntax/PythonNodes.h"
#include "syntax/SyntaxTree.h"

#include <QDir>
#include <QSet>

#include <memory>
#include <optional>

namespace je {

namespace {

using Framework = HttpEndpoint::Framework;

constexpr qsizetype kMaxFileChars = 512 * 1024;
constexpr qsizetype kMaxPathChars = 1024;
constexpr qsizetype kMaxHandlerChars = 200;
constexpr int kMaxFiles = 20000;
constexpr int kMaxEndpoints = 5000;
// 走訪深度上限，避免病態的深層巢狀耗盡堆疊 / A depth limit so pathological nesting cannot exhaust the stack.
constexpr int kMaxDepth = 64;

struct Router {
    Framework framework = Framework::Unknown;
    QString prefix;
};

struct Module {
    const QString& text;
    QString file;
    QHash<QString, Router> routers;
    Framework imported = Framework::Unknown;
    bool django = false;
    QList<HttpEndpoint> endpoints;
};

// 只接受一般字串常值：f 字串、位元組字串與串接的字串都無法靜態確定
// Only plain string literals: f-strings, bytes and concatenations cannot be read statically.
std::optional<QString> literal(const QString& text, TSNode node) {
    if (!py::is(node, "string") || ts_node_has_error(node)) {
        return {};
    }
    const uint32_t count = ts_node_named_child_count(node);
    if (count < 2) {
        return {};
    }
    const TSNode opening = ts_node_named_child(node, 0);
    const TSNode closing = ts_node_named_child(node, count - 1);
    if (!py::is(opening, "string_start") || !py::is(closing, "string_end")) {
        return {};
    }
    for (uint32_t i = 1; i + 1 < count; ++i) {
        if (py::is(ts_node_named_child(node, i), "interpolation")) {
            return {};
        }
    }
    const auto prefix = py::textOf(text, opening).chopped(py::textOf(text, closing).size()).toLower();
    if (prefix.contains(u'f') || prefix.contains(u'b')) {
        return {};
    }
    const auto value = text.mid(py::endOf(opening), py::startOf(closing) - py::endOf(opening));
    if (value.size() > kMaxPathChars || value.contains(u'\n')) {
        return {};
    }
    return value;
}

// 第 index 個位置參數 / The index-th positional argument.
TSNode positional(TSNode arguments, int index) {
    for (const TSNode argument : py::namedChildren(arguments)) {
        if (py::is(argument, "keyword_argument") || py::is(argument, "comment")) {
            continue;
        }
        if (py::is(argument, "list_splat") || py::is(argument, "dictionary_splat")) {
            break;
        }
        if (index-- == 0) {
            return argument;
        }
    }
    return {};
}

TSNode keyword(const QString& text, TSNode arguments, const char* name) {
    for (const TSNode argument : py::namedChildren(arguments)) {
        if (py::is(argument, "keyword_argument") && py::textOf(text, py::field(argument, "name")) == QLatin1String(name)) {
            return py::field(argument, "value");
        }
    }
    return {};
}

QString lastName(const QString& text, TSNode callee) {
    if (py::is(callee, "attribute")) {
        return py::textOf(text, py::field(callee, "attribute"));
    }
    return py::is(callee, "identifier") ? py::textOf(text, callee) : QString();
}

void readImport(Module& module, TSNode statement) {
    TSNode name = py::is(statement, "import_from_statement") ? py::field(statement, "module_name")
                                                             : ts_node_named_child(statement, 0);
    if (py::is(name, "aliased_import")) {
        name = py::field(name, "name");
    }
    const auto top = py::textOf(module.text, name).section(u'.', 0, 0);
    if (top == QLatin1String("fastapi")) {
        module.imported = Framework::FastApi;
    } else if (top == QLatin1String("flask") && module.imported == Framework::Unknown) {
        module.imported = Framework::Flask;
    } else if (top == QLatin1String("django")) {
        module.django = true;
    }
}

// app = Flask(…)、bp = Blueprint(…, url_prefix="/x")、router = APIRouter(prefix="/x")
void readAssignment(Module& module, TSNode assignment) {
    const TSNode target = py::field(assignment, "left");
    const TSNode call = py::field(assignment, "right");
    if (!py::is(target, "identifier") || !py::is(call, "call")) {
        return;
    }
    const auto kind = lastName(module.text, py::field(call, "function"));
    const TSNode arguments = py::field(call, "arguments");
    Router router;
    const char* prefixKeyword = nullptr;
    if (kind == QLatin1String("Flask") || kind == QLatin1String("Blueprint")) {
        router.framework = Framework::Flask;
        prefixKeyword = "url_prefix";
    } else if (kind == QLatin1String("FastAPI") || kind == QLatin1String("APIRouter")) {
        router.framework = Framework::FastApi;
        prefixKeyword = "prefix";
    } else {
        return;
    }
    router.prefix = literal(module.text, keyword(module.text, arguments, prefixKeyword)).value_or(QString());
    module.routers.insert(py::textOf(module.text, target), router);
}

QStringList methodList(const QString& text, TSNode value) {
    QStringList methods;
    if (!py::is(value, "list") && !py::is(value, "tuple") && !py::is(value, "set")) {
        return methods;
    }
    for (const TSNode element : py::namedChildren(value)) {
        if (const auto method = literal(text, element); method && !method->isEmpty()) {
            methods.append(method->toUpper());
        }
    }
    return methods;
}

QString joined(const QString& prefix, const QString& path) {
    if (prefix.isEmpty()) {
        return path;
    }
    if (path.isEmpty()) {
        return prefix;
    }
    return prefix.endsWith(u'/') && path.startsWith(u'/') ? prefix + path.mid(1) : prefix + path;
}

void place(HttpEndpoint& endpoint, TSNode node) {
    const TSPoint point = ts_node_start_point(node);
    endpoint.line = static_cast<int>(point.row);
    endpoint.column = static_cast<int>(point.column) / py::kBytesPerUnit;
}

bool isVerb(const QString& name) {
    static const QSet<QString> verbs{"get", "post", "put", "delete", "patch", "head", "options", "trace"};
    return verbs.contains(name);
}

// 一個路由裝飾器；物件不是已知的 app 或 router 時，路徑必須以 / 開頭才算數
// One route decorator. Unless the object is a known app or router, the path must start with a slash.
std::optional<HttpEndpoint> decoratorRoute(const Module& module, TSNode call) {
    const TSNode callee = py::field(call, "function");
    if (!py::is(callee, "attribute")) {
        return {};
    }
    const auto verb = py::textOf(module.text, py::field(callee, "attribute"));
    const bool route = verb == QLatin1String("route") || verb == QLatin1String("api_route");
    if (!route && !isVerb(verb) && verb != QLatin1String("websocket")) {
        return {};
    }
    const TSNode arguments = py::field(call, "arguments");
    const auto path = literal(module.text, positional(arguments, 0));
    const auto router = module.routers.constFind(py::textOf(module.text, py::field(callee, "object")));
    const bool known = router != module.routers.cend();
    if (!path || (!known && !path->startsWith(u'/'))) {
        return {};
    }
    HttpEndpoint endpoint;
    endpoint.framework = known ? router->framework : module.imported;
    if (endpoint.framework == Framework::Unknown && verb == QLatin1String("route")) {
        endpoint.framework = Framework::Flask;
    } else if (endpoint.framework == Framework::Unknown && (verb == QLatin1String("api_route") || verb == QLatin1String("websocket"))) {
        endpoint.framework = Framework::FastApi;
    }
    endpoint.path = joined(known ? router->prefix : QString(), *path);
    if (route) {
        endpoint.methods = methodList(module.text, keyword(module.text, arguments, "methods"));
        if (endpoint.methods.isEmpty()) {
            endpoint.methods = {QStringLiteral("GET")};
        }
    } else {
        endpoint.methods = {verb == QLatin1String("websocket") ? QStringLiteral("WS") : verb.toUpper()};
    }
    return endpoint;
}

void readDecorated(Module& module, TSNode decorated) {
    const TSNode definition = py::field(decorated, "definition");
    const TSNode name = py::field(definition, "name");
    if (!py::is(definition, "function_definition") || !py::is(name, "identifier")) {
        return;
    }
    for (const TSNode decorator : py::namedChildren(decorated)) {
        const TSNode call = py::is(decorator, "decorator") ? ts_node_named_child(decorator, 0) : TSNode{};
        if (!py::is(call, "call")) {
            continue;
        }
        if (auto endpoint = decoratorRoute(module, call)) {
            endpoint->handler = py::textOf(module.text, name);
            endpoint->file = module.file;
            place(*endpoint, name);
            module.endpoints.append(std::move(*endpoint));
        }
    }
}

// path("items/<int:id>/", views.item)；include() 只是轉到另一份 URLconf，不是端點
// path("items/<int:id>/", views.item). include() hands over to another URLconf and is not an endpoint.
void readDjangoCall(Module& module, TSNode call) {
    const TSNode callee = py::field(call, "function");
    const auto name = lastName(module.text, callee);
    const bool plain = py::is(callee, "identifier")
                       || py::textOf(module.text, py::field(callee, "object")).endsWith(QLatin1String("urls"));
    if (!plain || (name != QLatin1String("path") && name != QLatin1String("re_path") && name != QLatin1String("url"))) {
        return;
    }
    const TSNode arguments = py::field(call, "arguments");
    const auto route = literal(module.text, positional(arguments, 0));
    const TSNode view = positional(arguments, 1);
    if (!route || ts_node_is_null(view)
        || (py::is(view, "call") && lastName(module.text, py::field(view, "function")) == QLatin1String("include"))) {
        return;
    }
    HttpEndpoint endpoint;
    endpoint.framework = Framework::Django;
    endpoint.path = *route;
    endpoint.handler = py::textOf(module.text, view).simplified().left(kMaxHandlerChars);
    endpoint.file = module.file;
    place(endpoint, call);
    module.endpoints.append(std::move(endpoint));
}

void walk(Module& module, TSNode node, int depth) {
    if (depth > kMaxDepth || module.endpoints.size() >= kMaxEndpoints) {
        return;
    }
    if (py::is(node, "import_statement") || py::is(node, "import_from_statement")) {
        readImport(module, node);
        return;
    }
    if (py::is(node, "assignment")) {
        readAssignment(module, node);
    } else if (py::is(node, "decorated_definition")) {
        readDecorated(module, node);
    } else if (py::is(node, "call") && module.django) {
        readDjangoCall(module, node);
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
        walk(module, ts_node_named_child(node, i), depth + 1);
    }
}

// 便宜的預先篩選：沒有裝飾器也沒提到 Django 的檔案不必解析
// A cheap filter: a file without decorators or any mention of Django needs no parse.
bool mayDeclareRoutes(const QString& text) {
    return text.contains(u'@') || text.contains(QLatin1String("django"));
}

}  // namespace

QList<HttpEndpoint> pythonEndpoints(const QString& text, const QString& file) {
    if (text.isEmpty() || text.size() > kMaxFileChars || !mayDeclareRoutes(text)) {
        return {};
    }
    std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(), &ts_parser_delete);
    const auto* grammar = grammarFor(QStringLiteral("python"));
    if (!parser || !grammar || !ts_parser_set_language(parser.get(), grammar)) {
        return {};
    }
    std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree(
        ts_parser_parse_string_encoding(parser.get(), nullptr, reinterpret_cast<const char*>(text.utf16()),
                                        static_cast<uint32_t>(text.size() * py::kBytesPerUnit), TSInputEncodingUTF16LE),
        &ts_tree_delete);
    if (!tree) {
        return {};
    }
    Module module{text, file, {}, Framework::Unknown, false, {}};
    walk(module, ts_tree_root_node(tree.get()), 0);
    return module.endpoints;
}

EndpointScan scanEndpoints(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers,
                           const std::atomic_bool& cancel) {
    EndpointScan scan;
    const QDir base(root);
    int scanned = 0;
    for (const QString& relative : files) {
        if (cancel.load(std::memory_order_relaxed)) {
            return {};
        }
        if (!relative.endsWith(QLatin1String(".py"), Qt::CaseInsensitive)) {
            continue;
        }
        if (++scanned > kMaxFiles) {
            scan.limited = true;
            break;
        }
        const QString path = QDir::cleanPath(base.filePath(relative));
        for (auto& endpoint : pythonEndpoints(navigationText(path, buffers), path)) {
            if (scan.endpoints.size() >= kMaxEndpoints) {
                scan.limited = true;
                return scan;
            }
            scan.endpoints.append(std::move(endpoint));
        }
    }
    return scan;
}

}  // namespace je
