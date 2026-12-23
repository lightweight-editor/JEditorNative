#include "syntax/PythonRouteFacts.h"

#include "syntax/PythonIntentions.h"
#include "syntax/PythonNodes.h"

#include <QScopedValueRollback>
#include <QSet>

#include <algorithm>
#include <array>

namespace je::routes {

namespace {

using Framework = HttpEndpoint::Framework;

constexpr qsizetype kMaxFileChars = 512 * 1024;
constexpr qsizetype kMaxPathChars = 1024;
constexpr qsizetype kMaxHandlerChars = 200;
constexpr int kMaxFacts = 5000;
// 走訪深度上限，避免病態的深層巢狀耗盡堆疊 / A depth limit so pathological nesting cannot exhaust the stack.
constexpr int kMaxDepth = 64;

struct Reader {
    const QString& text;
    Facts facts;
    QHash<QString, QString> constants;
    Framework imported = Framework::Unknown;
    bool django = false;
    /// 目前在哪個 Django 樣式清單裡 / The Django pattern list being read, or -1.
    int patterns = -1;
};

void walk(Reader& reader, TSNode node, int depth);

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

// 前綴：沒有給是空字串，常值或本檔案的字串常數是它的值，其他的讀不出來
// A prefix: empty when absent, the value of a literal or of a string constant in this file, otherwise unknown.
QString prefixValue(const Reader& reader, TSNode node) {
    if (py::isNull(node) || py::is(node, "none")) {
        return {};
    }
    if (const auto value = literal(reader.text, node)) {
        return *value;
    }
    const auto constant = reader.constants.constFind(py::textOf(reader.text, node));
    return constant != reader.constants.cend() ? *constant : kUnknownPrefix;
}

// 第 index 個位置參數，沒有的話找同義的關鍵字參數 / The index-th positional argument, or else its keyword form.
TSNode argument(const QString& text, TSNode arguments, int index, const char* name) {
    if (py::isNull(arguments)) {
        return {};
    }
    bool positional = index >= 0;
    for (const TSNode item : py::namedChildren(arguments)) {
        if (py::is(item, "keyword_argument")) {
            if (py::textOf(text, py::field(item, "name")) == QLatin1String(name)) {
                return py::field(item, "value");
            }
        } else if (py::is(item, "list_splat") || py::is(item, "dictionary_splat")) {
            positional = false;
        } else if (positional && !py::is(item, "comment") && index-- == 0) {
            return item;
        }
    }
    return {};
}

TSNode keyword(const QString& text, TSNode arguments, const char* name) {
    return argument(text, arguments, -1, name);
}

QString lastName(const QString& text, TSNode callee) {
    if (py::is(callee, "attribute")) {
        return py::textOf(text, py::field(callee, "attribute"));
    }
    return py::is(callee, "identifier") ? py::textOf(text, callee) : QString();
}

// 名稱以「現在」的意義記下來：同一個檔案常重複用 app、bp 這種名稱
// A name is recorded with its meaning at this point, because one file often reuses names such as app or bp.
Ref refTo(const Reader& reader, TSNode node) {
    QStringList members;
    while (py::is(node, "attribute")) {
        members.prepend(py::textOf(reader.text, py::field(node, "attribute")));
        node = py::field(node, "object");
    }
    if (!py::is(node, "identifier")) {
        return {};
    }
    Ref ref = reader.facts.names.value(py::textOf(reader.text, node));
    if (!ref.isEmpty()) {
        ref.members += members;
    }
    return ref;
}

int addRouter(Reader& reader, const Router& router, const QString& name = {}) {
    const int index = static_cast<int>(reader.facts.routers.size());
    reader.facts.routers.append(router);
    if (!name.isEmpty()) {
        reader.facts.names.insert(name, Ref{index, {}, {}});
    }
    return index;
}

void noteFramework(Reader& reader, const QString& module) {
    const auto top = module.section(u'.', 0, 0);
    if (top == QLatin1String("fastapi")) {
        reader.imported = Framework::FastApi;
    } else if (top == QLatin1String("flask") && reader.imported == Framework::Unknown) {
        reader.imported = Framework::Flask;
    } else if (top == QLatin1String("django") || top == QLatin1String("rest_framework")) {
        reader.django = true;
    }
}

// import a.b 綁定的是 a，import a.b as c 綁定的是 a.b / import a.b binds a, while import a.b as c binds a.b.
void readImport(Reader& reader, TSNode statement) {
    for (const TSNode item : py::namedChildren(statement)) {
        const bool aliased = py::is(item, "aliased_import");
        const auto module = py::textOf(reader.text, aliased ? py::field(item, "name") : item);
        noteFramework(reader, module);
        const auto top = module.section(u'.', 0, 0);
        const auto name = aliased ? py::textOf(reader.text, py::field(item, "alias")) : top;
        reader.facts.names.insert(name, Ref{-1, Import{0, aliased ? module : top, {}}, {}});
    }
}

void readFromImport(Reader& reader, TSNode statement) {
    const TSNode source = py::field(statement, "module_name");
    const auto full = py::textOf(reader.text, source).remove(u' ');
    const auto module = full.mid(std::find_if(full.cbegin(), full.cend(), [](QChar c) { return c != u'.'; }) - full.cbegin());
    const int level = static_cast<int>(full.size() - module.size());
    if (level == 0) {
        noteFramework(reader, module);
    }
    for (const TSNode item : py::namedChildren(statement)) {
        if (ts_node_eq(item, source)) {
            continue;
        }
        const bool aliased = py::is(item, "aliased_import");
        if (aliased || py::is(item, "dotted_name")) {
            const auto name = py::textOf(reader.text, aliased ? py::field(item, "name") : item);
            const auto bound = aliased ? py::textOf(reader.text, py::field(item, "alias")) : name;
            reader.facts.names.insert(bound, Ref{-1, Import{level, module, name}, {}});
        }
    }
}

// app = Flask(…)、bp = Blueprint(…, url_prefix="/x")、router = APIRouter(prefix="/x")、router = DefaultRouter()
bool readRouter(Reader& reader, const QString& name, TSNode call) {
    if (!py::is(call, "call")) {
        return false;
    }
    const auto kind = lastName(reader.text, py::field(call, "function"));
    const TSNode arguments = py::field(call, "arguments");
    Router router;
    if (kind == QLatin1String("Flask") || kind == QLatin1String("Blueprint")) {
        router = {Framework::Flask, prefixValue(reader, keyword(reader.text, arguments, "url_prefix"))};
    } else if (kind == QLatin1String("FastAPI") || kind == QLatin1String("APIRouter")) {
        router = {Framework::FastApi, prefixValue(reader, keyword(reader.text, arguments, "prefix"))};
    } else if (reader.django && (kind == QLatin1String("DefaultRouter") || kind == QLatin1String("SimpleRouter"))) {
        router = {Framework::Django, {}, true};
    } else {
        return false;
    }
    addRouter(reader, router, name);
    return true;
}

void mountPatterns(Reader& reader, const Ref& child, const QString& prefix) {
    if (!child.isEmpty()) {
        reader.facts.mounts.append({child, Ref{reader.patterns, {}, {}}, prefix, false});
    }
}

// urlpatterns = shared_patterns + [path(…)]：名稱是另一份清單，其餘照常走訪
// urlpatterns = shared_patterns + [path(…)]: a name is another list, and anything else is walked as usual.
void readPatternPart(Reader& reader, TSNode node, int depth) {
    if (py::is(node, "identifier") || py::is(node, "attribute")) {
        mountPatterns(reader, refTo(reader, node), {});
    } else if (py::is(node, "binary_operator") && depth < kMaxDepth) {
        readPatternPart(reader, py::field(node, "left"), depth + 1);
        readPatternPart(reader, py::field(node, "right"), depth + 1);
    } else if (!py::isNull(node)) {
        walk(reader, node, depth + 1);
    }
}

bool looksLikePatterns(const Reader& reader, const QString& name, TSNode value) {
    if (name.endsWith(QLatin1String("patterns"))) {
        return true;
    }
    const auto text = py::is(value, "list") || py::is(value, "binary_operator") ? py::textOf(reader.text, value) : QString();
    return text.contains(QLatin1String("path(")) || text.contains(QLatin1String("url("));
}

// 回傳是否已經走訪過等號右邊 / Returns whether the right-hand side has been walked.
bool readAssignment(Reader& reader, TSNode assignment, bool extends, int depth) {
    const TSNode target = py::field(assignment, "left");
    const TSNode value = py::field(assignment, "right");
    if (!py::is(target, "identifier") || py::isNull(value)) {
        return false;
    }
    const auto name = py::textOf(reader.text, target);
    if (!extends && readRouter(reader, name, value)) {
        return false;
    }
    if (const auto constant = extends ? std::nullopt : literal(reader.text, value)) {
        reader.constants.insert(name, *constant);
        return false;
    }
    if (!reader.django || !looksLikePatterns(reader, name, value)) {
        return false;
    }
    const int known = extends ? reader.facts.names.value(name).local : -1;
    const QScopedValueRollback scope(reader.patterns, known >= 0 ? known : addRouter(reader, {Framework::Django, {}}, name));
    readPatternPart(reader, value, depth);
    return true;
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

void place(HttpEndpoint& endpoint, TSNode node) {
    const TSPoint point = ts_node_start_point(node);
    endpoint.line = static_cast<int>(point.row);
    endpoint.column = static_cast<int>(point.column) / py::kBytesPerUnit;
}

bool isVerb(const QString& name) {
    static const QSet<QString> verbs{"get", "post", "put", "delete", "patch", "head", "options", "trace"};
    return verbs.contains(name);
}

Framework decoratorFramework(const Reader& reader, const QString& verb) {
    if (reader.imported != Framework::Unknown) {
        return reader.imported;
    }
    if (verb == QLatin1String("route")) {
        return Framework::Flask;
    }
    return verb == QLatin1String("api_route") || verb == QLatin1String("websocket") ? Framework::FastApi : Framework::Unknown;
}

// 一個路由裝飾器；物件不是已知的 app 或 router 時，路徑必須以 / 開頭才算數
// One route decorator. Unless the object is a known app or router, the path must start with a slash.
std::optional<Route> decoratorRoute(const Reader& reader, TSNode call) {
    const TSNode callee = py::field(call, "function");
    if (!py::is(callee, "attribute")) {
        return {};
    }
    const auto verb = py::textOf(reader.text, py::field(callee, "attribute"));
    const bool route = verb == QLatin1String("route") || verb == QLatin1String("api_route");
    if (!route && !isVerb(verb) && verb != QLatin1String("websocket")) {
        return {};
    }
    const TSNode arguments = py::field(call, "arguments");
    const auto path = literal(reader.text, argument(reader.text, arguments, 0, "path"));
    Route result;
    result.router = refTo(reader, py::field(callee, "object"));
    result.needsRouter = path && !path->startsWith(u'/');
    if (!path || (result.needsRouter && result.router.isEmpty())) {
        return {};
    }
    result.endpoint.framework = decoratorFramework(reader, verb);
    result.endpoint.path = *path;
    if (route) {
        result.endpoint.methods = methodList(reader.text, keyword(reader.text, arguments, "methods"));
        if (result.endpoint.methods.isEmpty()) {
            result.endpoint.methods = {QStringLiteral("GET")};
        }
    } else {
        result.endpoint.methods = {verb == QLatin1String("websocket") ? QStringLiteral("WS") : verb.toUpper()};
    }
    return result;
}

void readDecorated(Reader& reader, TSNode decorated) {
    const TSNode definition = py::field(decorated, "definition");
    const TSNode name = py::is(definition, "function_definition") ? py::field(definition, "name") : TSNode{};
    if (!py::is(name, "identifier")) {
        return;
    }
    for (const TSNode decorator : py::namedChildren(decorated)) {
        const TSNode call = py::is(decorator, "decorator") ? ts_node_named_child(decorator, 0) : TSNode{};
        if (!py::is(call, "call")) {
            continue;
        }
        if (auto route = decoratorRoute(reader, call)) {
            route->endpoint.handler = py::textOf(reader.text, name);
            place(route->endpoint, name);
            reader.facts.routes.append(std::move(*route));
        }
    }
}

// app.include_router(users.router, prefix="/api")、app.register_blueprint(bp, url_prefix="/x")、app.mount("/sub", other)
void readMount(Reader& reader, const QString& method, TSNode parent, TSNode arguments) {
    Mount mount;
    if (method == QLatin1String("include_router")) {
        mount.child = refTo(reader, argument(reader.text, arguments, 0, "router"));
        mount.prefix = prefixValue(reader, keyword(reader.text, arguments, "prefix"));
    } else if (method == QLatin1String("register_blueprint")) {
        const TSNode prefix = keyword(reader.text, arguments, "url_prefix");
        mount.child = refTo(reader, argument(reader.text, arguments, 0, "blueprint"));
        mount.prefix = prefixValue(reader, prefix);
        mount.replacesPrefix = !py::isNull(prefix) && !py::is(prefix, "none");
    } else {
        mount.child = refTo(reader, argument(reader.text, arguments, 1, "app"));
        mount.prefix = prefixValue(reader, argument(reader.text, arguments, 0, "path"));
    }
    if (!mount.child.isEmpty()) {
        mount.parent = refTo(reader, parent);
        reader.facts.mounts.append(std::move(mount));
    }
}

// include("api.urls")、include(("api.urls", "api"))、include(router.urls)、include(extra_patterns)、include([path(…)])
void readInclude(Reader& reader, TSNode target, const QString& prefix, int depth) {
    if (py::is(target, "tuple")) {
        target = ts_node_named_child(target, 0);
    }
    if (const auto module = literal(reader.text, target)) {
        mountPatterns(reader, Ref{-1, Import{0, *module, {}}, {}}, prefix);
    } else if (py::is(target, "list")) {
        const int inner = addRouter(reader, {Framework::Django, {}});
        mountPatterns(reader, Ref{inner, {}, {}}, prefix);
        const QScopedValueRollback scope(reader.patterns, inner);
        walk(reader, target, depth + 1);
    } else {
        mountPatterns(reader, refTo(reader, target), prefix);
    }
}

void addPattern(Reader& reader, const QString& path, TSNode view, TSNode position, const Ref& router) {
    Route route;
    route.endpoint.framework = Framework::Django;
    route.endpoint.path = path;
    route.endpoint.handler = py::textOf(reader.text, view).simplified().left(kMaxHandlerChars);
    route.router = router;
    place(route.endpoint, position);
    reader.facts.routes.append(std::move(route));
}

// path("items/<int:id>/", views.item) 是端點；path("api/", include(…)) 只是把前綴交給另一份 URLconf
// path("items/<int:id>/", views.item) is an endpoint, while path("api/", include(…)) hands its prefix to another URLconf.
bool readPattern(Reader& reader, TSNode call, int depth) {
    const TSNode arguments = py::field(call, "arguments");
    const TSNode route = argument(reader.text, arguments, 0, "route");
    const TSNode view = argument(reader.text, arguments, 1, "view");
    if (py::isNull(route) || py::isNull(view)) {
        return false;
    }
    if (py::is(view, "call") && lastName(reader.text, py::field(view, "function")) == QLatin1String("include")) {
        readInclude(reader, argument(reader.text, py::field(view, "arguments"), 0, "arg"), prefixValue(reader, route), depth);
        return true;
    }
    if (const auto path = literal(reader.text, route)) {
        addPattern(reader, *path, view, call, Ref{reader.patterns, {}, {}});
    }
    return false;
}

// router.register("users", UserViewSet)：清單與單筆兩個網址；額外的 @action 不展開
// router.register("users", UserViewSet) makes a list and a detail URL. Extra @action methods are not expanded.
void readRegister(Reader& reader, TSNode call, const Ref& router) {
    const TSNode arguments = py::field(call, "arguments");
    const auto prefix = literal(reader.text, argument(reader.text, arguments, 0, "prefix"));
    const TSNode view = argument(reader.text, arguments, 1, "viewset");
    if (!prefix || py::isNull(view)) {
        return;
    }
    const QString list = prefix->isEmpty() ? QString() : *prefix + u'/';
    for (const QString& path : {list, list + QStringLiteral("<pk>/")}) {
        addPattern(reader, path, view, call, router);
        reader.facts.routes.last().needsRouter = true;
    }
}

bool readDjangoCall(Reader& reader, TSNode call, int depth) {
    const TSNode callee = py::field(call, "function");
    const auto name = lastName(reader.text, callee);
    const bool attribute = py::is(callee, "attribute");
    const TSNode object = attribute ? py::field(callee, "object") : TSNode{};
    if (name == QLatin1String("path") || name == QLatin1String("re_path") || name == QLatin1String("url")) {
        return (!attribute || py::textOf(reader.text, object).endsWith(QLatin1String("urls"))) && readPattern(reader, call, depth);
    }
    if (!attribute) {
        return false;
    }
    const Ref target = refTo(reader, object);
    const bool local = target.local >= 0 && target.members.isEmpty();
    const bool rest = local && reader.facts.routers.at(target.local).rest;
    if (name == QLatin1String("register") && (rest || target.import)) {
        readRegister(reader, call, target);
    } else if (local && !rest && reader.facts.routers.at(target.local).framework == Framework::Django
               && (name == QLatin1String("append") || name == QLatin1String("extend"))) {
        // urlpatterns.append(path(…))、urlpatterns.extend(more)
        const QScopedValueRollback scope(reader.patterns, target.local);
        readPatternPart(reader, argument(reader.text, py::field(call, "arguments"), 0, ""), depth);
        return true;
    }
    return false;
}

bool readCall(Reader& reader, TSNode call, int depth) {
    const TSNode callee = py::field(call, "function");
    if (py::is(callee, "attribute")) {
        const auto name = lastName(reader.text, callee);
        if (name == QLatin1String("include_router") || name == QLatin1String("register_blueprint") || name == QLatin1String("mount")) {
            readMount(reader, name, py::field(callee, "object"), py::field(call, "arguments"));
        }
    }
    return reader.django && readDjangoCall(reader, call, depth);
}

void walk(Reader& reader, TSNode node, int depth) {
    if (depth > kMaxDepth || reader.facts.routes.size() + reader.facts.mounts.size() >= kMaxFacts) {
        return;
    }
    if (py::is(node, "import_statement")) {
        readImport(reader, node);
        return;
    }
    if (py::is(node, "import_from_statement")) {
        readFromImport(reader, node);
        return;
    }
    const bool extends = py::is(node, "augmented_assignment");
    if ((extends || py::is(node, "assignment")) && readAssignment(reader, node, extends, depth)) {
        return;
    }
    if (py::is(node, "decorated_definition")) {
        readDecorated(reader, node);
    } else if (py::is(node, "call") && readCall(reader, node, depth)) {
        return;
    } else if (reader.patterns >= 0 && py::is(node, "list_splat")) {
        readPatternPart(reader, ts_node_named_child(node, 0), depth);
        return;
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
        walk(reader, ts_node_named_child(node, i), depth + 1);
    }
}

}  // namespace

bool mayDeclareRoutes(const QString& text) {
    static constexpr std::array hints{QLatin1String("django"),     QLatin1String("rest_framework"), QLatin1String("include_router"),
                                      QLatin1String("register_blueprint"), QLatin1String("APIRouter"),      QLatin1String("Blueprint"),
                                      QLatin1String("FastAPI"),    QLatin1String("Flask")};
    return text.contains(u'@') || std::any_of(hints.begin(), hints.end(), [&text](QLatin1String hint) { return text.contains(hint); });
}

Facts readRoutes(const QString& text, const QString& file) {
    Reader reader{text, {file, {}, {}, {}, {}}, {}};
    if (!text.isEmpty() && text.size() <= kMaxFileChars) {
        if (const PythonTree tree = parsePython(text)) {
            walk(reader, ts_tree_root_node(tree.get()), 0);
        }
    }
    return reader.facts;
}

}  // namespace je::routes
