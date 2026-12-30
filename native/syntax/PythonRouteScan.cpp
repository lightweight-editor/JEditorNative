#include "syntax/PythonProjectInternal.h"

#include <QSet>

namespace je::py::project {
namespace {

constexpr int kMaxArguments = 64;
constexpr int kMaxMethods = 16;
constexpr int kMaxVerb = 24;
constexpr int kMaxFactoryDepth = 2;

// 僅接受單一字串常值。空字串是合法的 Django 路徑，null 表示無法靜態判斷。
// Only accept a single literal. An empty Django route is valid, null means the value is dynamic.
QString literal(const Source& source, TSNode node) {
    if (!is(node, "string") || ts_node_has_error(node)) {
        return {};
    }
    QString value = source.label(node);
    const auto prefix = value.left(1).toLower();
    const bool raw = prefix == QStringLiteral("r");
    if (raw || prefix == QStringLiteral("u")) {
        value.remove(0, 1);
    }
    if (value.size() < 2 || (value.front() != u'\'' && value.front() != u'"') || value.back() != value.front()
        || value.contains(u'\n') || value.contains(u'\r') || value.startsWith(QString(3, value.front()))) {
        return {};
    }
    const auto body = value.sliced(1, value.size() - 2);
    if (raw || !body.contains(u'\\')) {
        return body;
    }
    QString decoded;
    for (qsizetype i = 0; i < body.size(); ++i) {
        if (body.at(i) == u'\\') {
            if (++i >= body.size() || !QStringLiteral("\\'\"").contains(body.at(i))) {
                return {};
            }
        }
        decoded += body.at(i);
    }
    return decoded;
}

struct Arguments {
    Arguments(const Source& source, TSNode call) {
        eachChild(field(call, "arguments"), [&](TSNode node) {
            if (values.size() + keywords.size() >= kMaxArguments) {
                return;
            }
            if (is(node, "keyword_argument")) {
                keywords.insert(source.label(field(node, "name")), field(node, "value"));
            } else {
                values.append(node);
            }
        });
    }

    TSNode get(int position, const QString& key) const {
        return keywords.value(key, values.value(position));
    }

    QList<TSNode> values;
    QHash<QString, TSNode> keywords;
};

QString methods(const Source& source, TSNode node) {
    if (isNull(node)) {
        return QStringLiteral("GET");
    }
    if (!is(node, "list") && !is(node, "tuple") && !is(node, "set")) {
        return {};
    }
    QStringList verbs;
    bool valid = true;
    eachChild(node, [&](TSNode item) {
        const QString verb = literal(source, item).toUpper();
        if (verb.isEmpty() || verb.size() > kMaxVerb || verbs.size() >= kMaxMethods) {
            valid = false;
        } else if (!verbs.contains(verb)) {
            verbs.append(verb);
        }
    });
    return valid ? verbs.join(QStringLiteral(", ")) : QString();
}

QString viewName(const Source& source, TSNode view) {
    if (is(view, "call")) {
        const auto fn = field(view, "function");
        if (is(fn, "attribute") && source.label(field(fn, "attribute")) == QStringLiteral("as_view")) {
            view = field(fn, "object");
        }
    }
    return source.resolve(view);
}

struct DjangoPatterns {
    const Source& source;
    RouteIndex& routes;

    void include(const QString& owner, TSNode call, const QString& prefix, int depth) const {
        auto child = Arguments(source, call).get(0, QStringLiteral("arg"));
        if (is(child, "tuple")) {
            child = firstChild(child);
        }
        QString name;
        if (is(child, "list")) {
            name = owner + u'#' + QString::number(startOf(child));
            group(name, child, depth + 1);
        } else if (is(child, "string")) {
            const auto module = literal(source, child);
            if (!module.isEmpty()) {
                name = qualify(module, QStringLiteral("urlpatterns"));
            }
        } else {
            name = source.resolve(child);
        }
        if (!name.isEmpty()) {
            routes.add(owner, Mount{PythonRoute::Django, name, prefix});
        }
    }

    void read(const QString& owner, TSNode call, int depth) const {
        if (!is(call, "call") || routes.full()) {
            return;
        }
        const auto fn = source.resolve(field(call, "function"));
        if (fn != QStringLiteral("django.urls.path") && fn != QStringLiteral("django.urls.re_path")
            && fn != QStringLiteral("django.conf.urls.url")) {
            return;
        }
        const Arguments args(source, call);
        const auto key = fn == QStringLiteral("django.urls.path") ? QStringLiteral("route") : QStringLiteral("regex");
        const auto pattern = literal(source, args.get(0, key));
        if (pattern.isNull()) {
            return;
        }
        routes.define(owner, PythonRoute::Django, {});
        const auto view = args.get(1, QStringLiteral("view"));
        if (is(view, "call") && source.resolve(field(view, "function")) == QStringLiteral("django.urls.include")) {
            include(owner, view, pattern, depth);
            return;
        }
        const auto name = literal(source, args.get(3, QStringLiteral("name")));
        PythonRoute route{PythonRoute::Django, QStringLiteral("*"), pattern, viewName(source, view),
                          name, source.point(call), {}};
        routes.add(owner, Declaration{std::move(route)});
    }

    void group(const QString& owner, TSNode value, int depth = 0) const {
        if (depth > kMaxDepth || routes.full()) {
            return;
        }
        if (is(value, "list") || is(value, "tuple")) {
            eachChild(value, [&](TSNode child) { read(owner, child, depth); });
        } else if (is(value, "binary_operator")) {
            eachChild(value, [&](TSNode child) { group(owner, child, depth + 1); });
        }
    }
};

struct WebRoutes {
    RouteIndex& routes;
    const std::atomic_bool& cancel;

    void assign(Source& source, const QString& scope, TSNode statement) {
        const auto left = field(statement, "left");
        const auto value = field(statement, "right");
        if (!is(left, "identifier")) {
            return;
        }
        const auto name = source.label(left);
        const auto owner = qualify(scope, name);
        if (!is(value, "call")) {
            DjangoPatterns{source, routes}.group(owner, value);
            return;
        }
        const auto fn = source.resolve(field(value, "function"));
        const bool flask = fn == QStringLiteral("flask.Flask") || fn == QStringLiteral("flask.Blueprint");
        if (!flask && fn != QStringLiteral("fastapi.FastAPI") && fn != QStringLiteral("fastapi.APIRouter")
            && fn != QStringLiteral("fastapi.routing.APIRouter")) {
            return;
        }
        const auto key = flask ? QStringLiteral("url_prefix") : QStringLiteral("prefix");
        const auto argument = Arguments(source, value).keywords.value(key);
        const auto prefix = literal(source, argument);
        if (!isNull(argument) && prefix.isNull()) {
            return;
        }
        source.bindings.insert(name, owner);
        routes.define(owner, flask ? PythonRoute::Flask : PythonRoute::FastAPI, prefix);
    }

    void declaration(const Source& source, const QString& owner, const QString& method, const Arguments& args,
                     TSNode at, const QString& handler, const NavigationPoint& target = {}) {
        static const QSet<QString> verbs = {"get", "post", "delete", "put", "patch", "options", "head", "trace"};
        const bool shared = verbs.contains(method);
        const bool flask = method == QStringLiteral("route") || method == QStringLiteral("add_url_rule");
        const bool socket = method == QStringLiteral("websocket");
        if (!shared && !flask && !socket && method != QStringLiteral("api_route") && method != QStringLiteral("add_api_route")) {
            return;
        }
        const auto key = flask || args.keywords.contains("rule") ? QStringLiteral("rule") : QStringLiteral("path");
        const auto pattern = literal(source, args.get(0, key));
        if (pattern.isNull()) {
            return;
        }
        const auto verb = shared ? method.toUpper() : socket ? QStringLiteral("WS")
                                                              : methods(source, args.keywords.value("methods"));
        const auto tag = flask ? args.get(1, QStringLiteral("endpoint")) : args.keywords.value("name");
        PythonRoute route{flask ? PythonRoute::Flask : PythonRoute::FastAPI, verb, pattern, handler,
                          literal(source, tag), source.point(at), target};
        routes.add(owner, Declaration{std::move(route), shared});
    }

    void registration(const Source& source, TSNode call) {
        const auto fn = field(call, "function");
        if (!is(fn, "attribute")) {
            return;
        }
        const auto method = source.label(field(fn, "attribute"));
        const auto object = field(fn, "object");
        const auto owner = source.resolve(object);
        if (owner.isEmpty()) {
            return;
        }
        if (method == QStringLiteral("append") || method == QStringLiteral("extend")) {
            const auto value = firstChild(field(call, "arguments"));
            const DjangoPatterns patterns{source, routes};
            if (method == QStringLiteral("append")) {
                patterns.read(owner, value, 0);
            } else {
                patterns.group(owner, value);
            }
        } else if (method == QStringLiteral("register_blueprint") || method == QStringLiteral("include_router")) {
            const bool flask = method == QStringLiteral("register_blueprint");
            const Arguments args(source, call);
            const auto child = source.resolve(args.get(0, flask ? QStringLiteral("blueprint") : QStringLiteral("router")));
            const auto arg = args.keywords.value(flask ? QStringLiteral("url_prefix") : QStringLiteral("prefix"));
            const auto prefix = literal(source, arg);
            if (!child.isEmpty() && (isNull(arg) || !prefix.isNull())) {
                routes.add(owner, Mount{flask ? PythonRoute::Flask : PythonRoute::FastAPI, child, prefix});
            }
        } else if (method == QStringLiteral("add_url_rule") || method == QStringLiteral("add_api_route")) {
            const Arguments args(source, call);
            const auto view = method == QStringLiteral("add_url_rule") ? args.get(2, QStringLiteral("view_func"))
                                                                       : args.get(1, QStringLiteral("endpoint"));
            declaration(source, owner, method, args, call, viewName(source, view));
        }
    }

    void decorators(const Source& source, const QString& handler, TSNode statement, TSNode name) {
        eachChild(statement, [&](TSNode decorator) {
            const auto call = firstChild(decorator);
            if (!is(decorator, "decorator") || !is(call, "call")) {
                return;
            }
            const auto fn = field(call, "function");
            if (!is(fn, "attribute")) {
                return;
            }
            const auto owner = source.resolve(field(fn, "object"));
            if (!owner.isEmpty()) {
                declaration(source, owner, source.label(field(fn, "attribute")), Arguments(source, call),
                            decorator, handler, source.point(name));
            }
        });
    }

    void scan(Source source, const QString& scope, TSNode body, int depth = 0) {
        eachChild(body, [&](TSNode statement) {
            if (routes.full() || cancel.load()) {
                return;
            }
            const bool decorated = is(statement, "decorated_definition");
            const auto node = decorated ? field(statement, "definition") : statement;
            if (depth > 0 && (is(node, "import_statement") || is(node, "import_from_statement"))) {
                bindImports(source, node);
            } else if (is(node, "function_definition")) {
                const auto name = field(node, "name");
                if (source.label(name).isEmpty()) {
                    return;
                }
                const auto handler = qualify(scope, source.label(name));
                if (decorated) {
                    decorators(source, handler, statement, name);
                }
                // Flask 常在 create_app 內註冊路由。每個函式的區域變數保持獨立。
                // Flask factories often register routes inside create_app. Isolate each function's local bindings.
                if (depth < kMaxFactoryDepth) {
                    scan(source, handler, field(node, "body"), depth + 1);
                }
            } else if (is(node, "expression_statement")) {
                const auto expr = firstChild(node);
                if (is(expr, "assignment") || is(expr, "augmented_assignment")) {
                    assign(source, scope, expr);
                } else if (is(expr, "call")) {
                    registration(source, expr);
                }
            }
        });
    }
};

}  // namespace

void RouteIndex::collect(const Source& source, TSNode root, const std::atomic_bool& cancel) {
    WebRoutes{*this, cancel}.scan(source, source.module, root);
}

}  // namespace je::py::project
