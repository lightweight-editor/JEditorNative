#include "PythonProjectFixture.h"

namespace {

const je::PythonRoute* find(const je::PythonProject& project, const QString& pattern) {
    for (const auto& route : project.routes) {
        if (route.pattern == pattern) {
            return &route;
        }
    }
    return nullptr;
}

}  // namespace

class TestPythonRoutes : public QObject {
    Q_OBJECT

private slots:
    void followsDjangoIncludesAndResolvedViews() {
        PythonProjectFixture p;
        p.file("site/urls.py", "from django.urls import include, path as url\n"
                              "urlpatterns = [url('api/', include('pkg.urls'))]\n"
                              "urlpatterns += [url('version/', include(('pkg.urls', 'pkg'), namespace='v'))]\n");
        p.file("pkg/urls.py", "from django.urls import path, re_path, include\n"
                             "from . import views as v\n"
                             "urlpatterns = [path('detail/<int:pk>/', v.detail, name='detail')]\n"
                             "urlpatterns.append(re_path(r'^docs/(?P<name>\\w+)/$', v.Docs.as_view()))\n"
                             "urlpatterns.extend([path('', v.index)])\n"
                             "other = [path('unused/', v.index)]\n");
        p.file("pkg/views.py", "def index(request): pass\nclass Docs: pass\ndef detail(request): pass\n");
        const auto project = p.index();
        QVERIFY(!project.limited);
        QCOMPARE(project.routes.size(), 6);
        const auto* detail = find(project, "api/detail/<int:pk>/");
        QVERIFY(detail);
        QCOMPARE(detail->framework, je::PythonRoute::Django);
        QCOMPARE(detail->method, QString("*"));
        QCOMPARE(detail->name, QString("detail"));
        QCOMPARE(detail->handler, QString("pkg.views.detail"));
        QCOMPARE(detail->point.path, p.dir.filePath("pkg/urls.py"));
        QCOMPARE(detail->point.line, 2);
        QCOMPARE(detail->point.column, 15);
        QCOMPARE(detail->target.path, p.dir.filePath("pkg/views.py"));
        QCOMPARE(detail->target.line, 2);
        QCOMPARE(detail->target.column, 4);
        const auto* docs = find(project, "version/docs/(?P<name>\\w+)/$");
        QVERIFY(docs);
        QCOMPARE(docs->handler, QString("pkg.views.Docs"));
        QCOMPARE(docs->target.line, 1);
        QVERIFY(find(project, "api/"));
        QVERIFY(!find(project, "unused/"));
    }

    void djangoImportsListsAndCyclicIncludes() {
        PythonProjectFixture p;
        p.file("urls.py", "import django.urls as u\nfrom routes import patterns\n"
                          "urlpatterns = [u.path('v1/', u.include(patterns)), u.path('v2/', u.include('auxiliary'))]\n");
        p.file("routes.py", "from django.urls import path\npatterns = [path('ok/', welcome)]\n");
        p.file("auxiliary.py", "from django.urls import include, path\n"
                               "urlpatterns = [path('cycle/', include('urls')), path('test/', landing)]\n");
        const auto project = p.index();
        QCOMPARE(project.routes.size(), 2);
        QVERIFY(find(project, "v1/ok/"));
        QVERIFY(find(project, "v2/test/"));
        QVERIFY(project.limited);
    }

    void flaskBlueprintsRespectOverridesAndDecorators() {
        PythonProjectFixture p;
        p.file("app.py", "from flask import Flask as Server\nfrom endpoints import api as bp\n"
                         "app = Server(__name__)\napp.register_blueprint(bp, url_prefix='/users')\n"
                         "@app.get('/health')\ndef status(): return 'up'\n"
                         "app.add_url_rule('/ping', 'ping', status, methods=['GET'])\n");
        p.file("endpoints.py", "import flask as f\napi = f.Blueprint('users', __name__, url_prefix='/ignored')\n"
                               "@api.route('/<int:id>', methods=['GET', 'PATCH'], endpoint='profile')\n"
                               "@api.post('/new')\nasync def edit(id): pass\n");
        const auto project = p.index();
        QCOMPARE(project.routes.size(), 4);
        const auto* route = find(project, "/users/<int:id>");
        QVERIFY(route);
        QCOMPARE(route->framework, je::PythonRoute::Flask);
        QCOMPARE(route->method, QString("GET, PATCH"));
        QCOMPARE(route->handler, QString("endpoints.edit"));
        QCOMPARE(route->name, QString("profile"));
        QCOMPARE(route->point.line, 2);
        QCOMPARE(route->target.line, 4);
        QCOMPARE(route->target.column, 10);
        QVERIFY(!find(project, "/users/ignored/<int:id>"));
        QVERIFY(find(project, "/users/new"));
        const auto* ping = find(project, "/ping");
        QVERIFY(ping);
        QCOMPARE(ping->target.line, 5);
    }

    void fastApiRouterPrefixesAreAdditiveAcrossModules() {
        PythonProjectFixture p;
        p.file("web.py", "from fastapi import FastAPI\nfrom api import router\napi = FastAPI()\n"
                         "api.include_router(router, prefix='/api')\napi.include_router(router, prefix='/legacy')\n");
        p.file("api.py", "import fastapi\nfrom accounts import router as children\n"
                         "router = fastapi.APIRouter(prefix='/v1')\nrouter.include_router(children, prefix='/team')\n");
        p.file("accounts.py", "raise RuntimeError('do not run this file')\nfrom fastapi import APIRouter as R\n"
                              "router = R(prefix='/me')\n"
                              "@router.api_route(path='/{id}', methods=('get', 'post'), name='account')\n"
                              "async def read(id): pass\n@router.websocket('/ws')\nasync def chat(): pass\n", true);
        const auto project = p.index();
        QCOMPARE(project.routes.size(), 4);
        const auto* route = find(project, "/api/v1/team/me/{id}");
        QVERIFY(route);
        QCOMPARE(route->method, QString("GET, POST"));
        QCOMPARE(route->framework, je::PythonRoute::FastAPI);
        QCOMPARE(route->handler, QString("accounts.read"));
        QCOMPARE(route->name, QString("account"));
        QCOMPARE(route->point.path, p.dir.filePath("accounts.py"));
        QCOMPARE(route->point.line, 3);
        const auto* socket = find(project, "/legacy/v1/team/me/ws");
        QVERIFY(socket);
        QCOMPARE(socket->method, QString("WS"));
    }

    void excludesUnrelatedCallsAndDynamicRoutes() {
        PythonProjectFixture p;
        p.file("views.py", "from flask import Flask, Blueprint\nfrom fake import path\n"
                           "urlpatterns = [path('noise/', helper)]\n"
                           "blue = Blueprint('users', __name__, url_prefix='/ok')\napp = Flask(__name__)\n"
                           "@cache.get('/ignored')\ndef helper(): pass\n"
                           "@app.get(f'/dynamic/{name}')\ndef bad(): pass\n"
                           "@app.route(PREFIX + '/skip')\ndef skip(): pass\n"
                           "@blue.route('/item')\ndef item(): pass\n");
        const auto project = p.index();
        QCOMPARE(project.routes.size(), 1);
        QCOMPARE(project.routes.first().pattern, QString("/ok/item"));
        QCOMPARE(project.routes.first().method, QString("GET"));
    }

    void djangoInlineListsAndNamedRegexArguments() {
        PythonProjectFixture p;
        p.file("urls.py", "from django.urls import include, path, re_path\n"
                          "urlpatterns = [path('api/', include([re_path(regex=r'^check/$', view=health)]))]\n");
        const auto project = p.index();
        QCOMPARE(project.routes.size(), 1);
        QCOMPARE(project.routes.first().pattern, QString("api/check/$"));
    }

    void factoryImportsAndDefaultPrefixes() {
        PythonProjectFixture p;
        p.file("pkg/api.py", "from flask import Blueprint\n"
                             "bp = Blueprint('bp', __name__, url_prefix='/items')\n"
                             "@bp.get(rule='/detail')\ndef get_item(): pass\n");
        p.file("pkg/app.py", "def create_app():\n"
                             "    from flask import Flask\n    from .api import bp\n"
                             "    app = Flask(__name__)\n    app.register_blueprint(bp, url_prefix='/catalog')\n"
                             "    app.register_blueprint(bp)\n    return app\n");
        const auto project = p.index();
        QCOMPARE(project.routes.size(), 2);
        QVERIFY(find(project, "/items/detail"));
        QVERIFY(find(project, "/catalog/detail"));
    }

    void cutsOffExponentialMounts() {
        PythonProjectFixture p;
        QString source = "from fastapi import FastAPI, APIRouter\napp = FastAPI()\n";
        for (int i = 0; i < 14; ++i) {
            const auto parent = i ? QStringLiteral("r%1").arg(i - 1) : QStringLiteral("app");
            source += QStringLiteral("r%1 = APIRouter()\n%2.include_router(r%1, prefix='/a')\n"
                                     "%2.include_router(r%1, prefix='/b')\n").arg(i).arg(parent);
        }
        p.file("api.py", source + "@r13.get('/ok')\ndef check(): pass\n");
        const auto project = p.index();
        QVERIFY(project.limited);
        QVERIFY(!project.routes.isEmpty());
        QVERIFY(project.routes.size() <= 4000);
    }

    void factoryScopesKeepLocallyNamedRoutersApart() {
        PythonProjectFixture p;
        p.file("app.py", "from flask import Flask\n"
                         "def create_app():\n    app = Flask(__name__)\n"
                         "    @app.get('/health')\n    def health(): pass\n    return app\n"
                         "def decoy():\n    @app.get('/decoy')\n    def ignored(): pass\n");
        const auto project = p.index();
        QCOMPARE(project.routes.size(), 1);
        QCOMPARE(project.routes.first().pattern, QString("/health"));
        QCOMPARE(project.routes.first().point.line, 3);
        QCOMPARE(project.routes.first().point.column, 4);
        QCOMPARE(project.routes.first().target.line, 4);
    }
};

QTEST_GUILESS_MAIN(TestPythonRoutes)
#include "test_python_routes.moc"
