#include "core/FileIndex.h"
#include "core/LspTypes.h"
#include "syntax/PythonEndpoints.h"
#include "ui/CodeEditor.h"
#include "ui/EndpointsPanel.h"

#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

namespace {

using je::HttpEndpoint;
using Framework = HttpEndpoint::Framework;

// 每個端點寫成 "方法 路徑 -> 處理函式 @行" 方便比對 / Each endpoint as "methods path -> handler @line".
QStringList describe(const QList<HttpEndpoint>& endpoints) {
    QStringList lines;
    for (const auto& endpoint : endpoints) {
        lines.append(QStringLiteral("%1 %2 -> %3 @%4")
                         .arg(endpoint.methods.join(u','), endpoint.path, endpoint.handler)
                         .arg(endpoint.line));
    }
    return lines;
}

void write(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

// 用未存檔的內容當整個專案，每個端點寫成 "檔案 方法 路徑 -> 處理函式"
// The whole project comes from unsaved text, and each endpoint reads "file methods path -> handler".
QStringList scanProject(const QList<QPair<QString, QString>>& sources) {
    const QDir root(QDir::tempPath() + "/jeditor-endpoints");
    QStringList files;
    QHash<QString, QString> buffers;
    for (const auto& [name, text] : sources) {
        files.append(name);
        buffers.insert(je::pathKey(root.filePath(name)), text);
    }
    QStringList lines;
    for (const auto& endpoint : je::scanEndpoints(root.path(), files, buffers, false).endpoints) {
        lines.append(QStringLiteral("%1 %2 %3 -> %4").arg(root.relativeFilePath(endpoint.file),
                                                          endpoint.methods.isEmpty() ? QStringLiteral("ANY") : endpoint.methods.join(u','),
                                                          endpoint.path, endpoint.handler));
    }
    return lines;
}

}  // namespace

class TestEndpoints : public QObject {
    Q_OBJECT

private slots:
    void flaskRoutesJoinTheBlueprintPrefixAndReadMethods() {
        const QString code = "from flask import Flask, Blueprint\n"
                             "app = Flask(__name__)\n"
                             "bp = Blueprint('api', __name__, url_prefix='/api/')\n"
                             "@app.route('/', methods=['GET', 'post'])\n"
                             "def index(): pass\n"
                             "@bp.get('/items/<int:id>')\n"
                             "@login_required\n"
                             "def item(id): pass\n"
                             "def create_app():\n"
                             "    inner = Flask(__name__)\n"
                             "    @inner.route('/health')\n"
                             "    def health(): pass\n"
                             "@app.route(f'/{name}')\n"
                             "def dynamic(): pass\n";
        const auto endpoints = je::pythonEndpoints(code, "app.py");
        QCOMPARE(describe(endpoints), QStringList({"GET,POST / -> index @4", "GET /api/items/<int:id> -> item @7",
                                                   "GET /health -> health @11"}));
        for (const auto& endpoint : endpoints) {
            QCOMPARE(endpoint.framework, Framework::Flask);
            QCOMPARE(endpoint.file, QString("app.py"));
        }
        QCOMPARE(endpoints.at(0).column, 4);
    }

    void fastApiRoutersWebSocketsAndUnrelatedDecorators() {
        const QString code = "from fastapi import APIRouter, FastAPI\n"
                             "app = FastAPI()\n"
                             "router = APIRouter(prefix=\"/users\")\n"
                             "@router.get(\"\")\n"
                             "async def users(): ...\n"
                             "@router.delete(\"/{user_id}\")\n"
                             "async def remove(user_id: int): ...\n"
                             "@app.websocket(\"/ws\")\n"
                             "async def socket(ws): ...\n"
                             "@app.api_route(\"/both\", methods=(\"PUT\", \"PATCH\"))\n"
                             "def both(): ...\n"
                             "@cache.get(\"key\")\n"
                             "def cached(): ...\n"
                             "@app.get(b\"/bytes\")\n"
                             "def raw(): ...\n";
        const auto endpoints = je::pythonEndpoints(code, "main.py");
        QCOMPARE(describe(endpoints), QStringList({"GET /users -> users @4", "DELETE /users/{user_id} -> remove @6",
                                                   "WS /ws -> socket @8", "PUT,PATCH /both -> both @10"}));
        for (const auto& endpoint : endpoints) {
            QCOMPARE(endpoint.framework, Framework::FastApi);
        }
    }

    void djangoUrlsSkipIncludesAndUnrelatedPathCalls() {
        const QString code = "from django.urls import include, path, re_path\n"
                             "from . import views\n"
                             "urlpatterns = [\n"
                             "    path('', views.index, name='index'),\n"
                             "    re_path(r'^item/(?P<pk>\\d+)/$', views.Detail.as_view()),\n"
                             "    path('api/', include('api.urls')),\n"
                             "    os.path('x', views.other),\n"
                             "]\n";
        const auto endpoints = je::pythonEndpoints(code, "urls.py");
        QCOMPARE(describe(endpoints), QStringList({"  -> views.index @3",
                                                   R"j( ^item/(?P<pk>\d+)/$ -> views.Detail.as_view() @4)j"}));
        QCOMPARE(endpoints.at(0).framework, Framework::Django);
        QVERIFY(endpoints.at(0).methods.isEmpty());
        QVERIFY(je::pythonEndpoints("path('x', view)\n", "urls.py").isEmpty());
    }

    void djangoIncludesCarryTheirPrefixAcrossFiles() {
        const auto lines = scanProject({
            {"site/manage.py", "import os\n"},
            {"site/config/__init__.py", ""},
            {"site/config/urls.py",
             "from django.urls import include, path, re_path\n"
             "from blog import urls as blog_urls\n"
             "from shop.urls import extra\n"
             "shared = [path('about/', views.about)]\n"
             "urlpatterns = shared + [\n"
             "    path('admin/', admin.site.urls),\n"
             "    path('api/', include(('api.urls', 'api'), namespace='v1')),\n"
             "    re_path(r'^legacy/', include('api.urls')),\n"
             "    path('blog/', include(blog_urls)),\n"
             "    path('nested/', include([path('a/', views.a), path('b/', include(extra))])),\n"
             "    path('accounts/', include('django.contrib.auth.urls')),\n"
             "]\n"
             "urlpatterns += [path('late/', views.late)]\n"
             "if settings.DEBUG:\n"
             "    urlpatterns.append(path('debug/', views.debug))\n"},
            {"site/api/__init__.py", ""},
            {"site/api/urls.py", "from django.urls import path, re_path\nurlpatterns = [re_path(r'^users/$', views.users)]\n"},
            {"site/blog/urls.py", "from django.urls import path\nurlpatterns = [path('', views.index)]\n"},
            {"site/shop/urls.py", "from django.urls import path\nextra = [path('cart/', views.cart)]\n"},
            {"site/alone/urls.py", "from django.urls import path\nurlpatterns = [path('alone/', views.alone)]\n"},
        });
        QCOMPARE(lines, QStringList({"site/config/urls.py ANY about/ -> views.about", "site/config/urls.py ANY admin/ -> admin.site.urls",
                                     "site/config/urls.py ANY nested/a/ -> views.a", "site/config/urls.py ANY late/ -> views.late",
                                     "site/config/urls.py ANY debug/ -> views.debug", "site/api/urls.py ANY api/users/$ -> views.users",
                                     "site/api/urls.py ANY ^legacy/users/$ -> views.users", "site/blog/urls.py ANY blog/ -> views.index",
                                     "site/shop/urls.py ANY nested/b/cart/ -> views.cart",
                                     "site/alone/urls.py ANY alone/ -> views.alone"}));
    }

    void djangoRestRoutersListTheirViewSets() {
        const auto lines = scanProject({
            {"config/urls.py", "from django.urls import include, path\nfrom api.routers import router\n"
                               "urlpatterns = [path('api/', include(router.urls)), path('v2/', include('api.v2'))]\n"},
            {"api/routers.py", "from rest_framework import routers\nrouter = routers.DefaultRouter()\n"
                               "router.register(r'users', UserViewSet, basename='user')\n"},
            {"api/v2.py", "from rest_framework.routers import SimpleRouter\nrouter = SimpleRouter()\n"
                          "router.register('items', views.Items)\nurlpatterns = router.urls\nadmin.site.register('x', Model)\n"},
        });
        QCOMPARE(lines, QStringList({"api/routers.py ANY api/users/ -> UserViewSet", "api/routers.py ANY api/users/<pk>/ -> UserViewSet",
                                     "api/v2.py ANY v2/items/ -> views.Items", "api/v2.py ANY v2/items/<pk>/ -> views.Items"}));
    }

    void fastApiRoutersAreFollowedThroughImports() {
        const auto lines = scanProject({
            {"src/app/__init__.py", ""},
            {"src/app/main.py", "from fastapi import FastAPI\nfrom fastapi.staticfiles import StaticFiles\n"
                                "from app.api import api_router\nfrom app import admin\nfrom .core import settings\n"
                                "VERSION = '/v1'\n"
                                "app = FastAPI()\napp.include_router(api_router, prefix=VERSION)\n"
                                "app.include_router(api_router, prefix=settings.PREFIX, tags=['x'])\n"
                                "app.mount('/admin', admin.app)\napp.mount('/static', StaticFiles(directory='s'))\n"},
            {"src/app/api/__init__.py", "from .router import api_router\n"},
            {"src/app/api/router.py", "from fastapi import APIRouter\nfrom app.api.routes import users\nfrom app.api.routes.items import router as items\n"
                                      "api_router = APIRouter()\napi_router.include_router(users.router, prefix='/users')\n"
                                      "api_router.include_router(items)\n"},
            {"src/app/api/routes/users.py", "from fastapi import APIRouter\nrouter = APIRouter()\n@router.get('')\ndef users(): ...\n"},
            {"src/app/api/routes/items.py", "from fastapi import APIRouter\nrouter = APIRouter(prefix='/items')\n@router.post('/{id}')\ndef add(id): ...\n"},
            {"src/app/admin.py", "from fastapi import FastAPI\napp = FastAPI()\n@app.get('/stats')\ndef stats(): ...\n"},
            // 測試自己組的 app 不算 / An app that a test puts together does not count.
            {"tests/test_users.py", "from fastapi import FastAPI\nfrom app.api.routes.users import router\napp = FastAPI()\n"
                                    "app.include_router(router, prefix='/fake')\n"},
        });
        QCOMPARE(lines, QStringList({"src/app/api/routes/users.py GET /v1/users -> users", "src/app/api/routes/users.py GET …/users -> users",
                                     "src/app/api/routes/items.py POST /v1/items/{id} -> add",
                                     "src/app/api/routes/items.py POST …/items/{id} -> add", "src/app/admin.py GET /admin/stats -> stats"}));
    }

    void flaskBlueprintsUseThePrefixOfTheirRegistration() {
        const auto lines = scanProject({
            {"shop/__init__.py", "from flask import Flask\ndef create_app():\n    app = Flask(__name__)\n"
                                 "    from . import auth\n    app.register_blueprint(auth.bp)\n"
                                 "    from shop.main import bp as main_bp\n    app.register_blueprint(main_bp, url_prefix='/main')\n"
                                 "    from .parent import parent\n    app.register_blueprint(parent, url_prefix='/parent')\n"
                                 "    return app\n"},
            {"shop/auth.py", "from flask import Blueprint\nbp = Blueprint('auth', __name__, url_prefix='/auth')\n@bp.route('/login', methods=['POST'])\ndef login(): ...\n"},
            // 名稱在 __init__.py，路由在另一個檔案 / The name lives in __init__.py and the routes in another file.
            {"shop/main/__init__.py", "from flask import Blueprint\nbp = Blueprint('main', __name__, url_prefix='/own')\nfrom shop.main import routes\n"},
            {"shop/main/routes.py", "from shop.main import bp\n@bp.route('/')\ndef index(): ...\n"},
            {"shop/parent.py", "from flask import Blueprint\nfrom .child import child\nparent = Blueprint('p', __name__)\nparent.register_blueprint(child)\n"},
            {"shop/child.py", "from flask import Blueprint\nchild = Blueprint('c', __name__, url_prefix='child')\n@child.get('/x')\ndef x(): ...\n"},
        });
        QCOMPARE(lines, QStringList({"shop/auth.py POST /auth/login -> login", "shop/main/routes.py GET /main/ -> index",
                                     "shop/child.py GET /parent/child/x -> x"}));
    }

    void circularMountsAndMissingModulesEnd() {
        const auto lines = scanProject({
            {"a.py", "from fastapi import APIRouter\nfrom b import router as other\nfrom gone import missing\nrouter = APIRouter()\n"
                     "router.include_router(other, prefix='/b')\nrouter.include_router(router, prefix='/self')\n"
                     "router.include_router(missing, prefix='/gone')\n@router.get('/a')\ndef a(): ...\n@missing.get('key')\ndef cached(): ...\n"},
            {"b.py", "from fastapi import APIRouter\nfrom a import router as other\nrouter = APIRouter()\n"
                     "router.include_router(other, prefix='/a')\n@router.get('/b')\ndef b(): ...\n"},
            {"c.py", "from c import name\nfrom flask import Flask\n@name.get('/c')\ndef c(): ...\n"},
            {"urls.py", "from django.urls import include, path\nurlpatterns = [path('again/', include('urls')), path('x/', view)]\n"},
        });
        for (const char* handler : {" -> a", " -> b", " -> c", " -> view"}) {
            QVERIFY2(!lines.filter(handler).isEmpty(), handler);
        }
        QVERIFY(lines.filter("cached").isEmpty());
        QVERIFY(lines.size() < 20);
    }

    void positionsAreUtf16AndBrokenSourceIsHarmless() {
        const QString code = "from flask import Flask\napp = Flask(__name__)\n@app.route('/路徑')\ndef 首頁(): pass\n";
        const auto endpoints = je::pythonEndpoints(code, "app.py");
        QCOMPARE(endpoints.size(), 1);
        QCOMPARE(endpoints.at(0).path, QString("/路徑"));
        QCOMPARE(endpoints.at(0).handler, QString("首頁"));
        QCOMPARE(endpoints.at(0).line, 3);
        QCOMPARE(endpoints.at(0).column, 4);
        // 寫到一半的程式只需不出錯；類別不是處理函式 / Half-typed code only must not fail. A class is no handler.
        for (const QString broken : {"from django.urls import path\nurlpatterns += [path('a', include(\n", "from . import\n",
                                     "from fastapi import FastAPI\napp.include_router(\napp.mount()\n", "@app.route('/x'\ndef f(:\n", "@app.route(\n", "@\n", "@app.route('/x')\n"}) {
            QVERIFY2(je::pythonEndpoints(broken, "broken.py").size() <= 1, qPrintable(broken));
        }
        QVERIFY(je::pythonEndpoints("@app.route('/x')\nclass C: pass\n", "c.py").isEmpty());
    }

    void projectScanPrefersUnsavedBuffersAndStopsWhenCancelled() {
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "from flask import Flask\napp = Flask(__name__)\n@app.route('/disk')\ndef disk(): pass\n");
        write(dir.filePath("pkg/urls.py"), "from django.urls import path\nurlpatterns = [path('p/', view)]\n");
        write(dir.filePath("notes.txt"), "@app.route('/ignored')\n");
        const QHash<QString, QString> buffers{
            {je::pathKey(dir.filePath("app.py")),
             "from flask import Flask\napp = Flask(__name__)\n@app.route('/unsaved')\ndef fresh(): pass\n"}};
        const QStringList files{"app.py", "pkg/urls.py", "notes.txt"};
        std::atomic_bool cancel = false;
        const auto scan = je::scanEndpoints(dir.path(), files, buffers, cancel);
        QVERIFY(!scan.limited);
        QCOMPARE(describe(scan.endpoints), QStringList({"GET /unsaved -> fresh @3", " p/ -> view @1"}));
        QCOMPARE(scan.endpoints.at(1).file, QDir::cleanPath(dir.filePath("pkg/urls.py")));
        cancel = true;
        QVERIFY(je::scanEndpoints(dir.path(), files, buffers, cancel).endpoints.isEmpty());
    }

    void panelListsFiltersAndOpensEndpoints() {
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "from fastapi import FastAPI\napp = FastAPI()\n@app.get('/users')\ndef users(): ...\n"
                                      "@app.post('/orders')\ndef order(): ...\n");
        je::FileIndex index;
        index.rebuild(dir.path());
        QTRY_VERIFY(index.isReady());
        je::EndpointsPanel panel(&index, [] { return QList<je::CodeEditor*>{}; });
        QSignalSpy opened(&panel, &je::EndpointsPanel::locationActivated);
        panel.show();
        auto* list = panel.findChild<QTreeWidget*>();
        QVERIFY(list);
        QTRY_COMPARE(list->topLevelItemCount(), 2);
        QCOMPARE(list->topLevelItem(0)->text(1), QString("/orders"));
        panel.findChild<QLineEdit*>()->setText("user");
        QVERIFY(list->topLevelItem(0)->isHidden());
        QVERIFY(!list->topLevelItem(1)->isHidden());
        emit list->itemActivated(list->topLevelItem(1), 0);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.at(0).at(0).toString(), QDir::cleanPath(dir.filePath("app.py")));
        QCOMPARE(opened.at(0).at(1).toInt(), 3);
        write(dir.filePath("app.py"), "x = 1\n");
        panel.markStale();
        QTRY_COMPARE(list->topLevelItemCount(), 0);
    }
};

QTEST_MAIN(TestEndpoints)
#include "test_endpoints.moc"
