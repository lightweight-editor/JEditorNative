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

    void positionsAreUtf16AndBrokenSourceIsHarmless() {
        const QString code = "from flask import Flask\napp = Flask(__name__)\n@app.route('/路徑')\ndef 首頁(): pass\n";
        const auto endpoints = je::pythonEndpoints(code, "app.py");
        QCOMPARE(endpoints.size(), 1);
        QCOMPARE(endpoints.at(0).path, QString("/路徑"));
        QCOMPARE(endpoints.at(0).handler, QString("首頁"));
        QCOMPARE(endpoints.at(0).line, 3);
        QCOMPARE(endpoints.at(0).column, 4);
        // 寫到一半的程式只需不出錯；類別不是處理函式 / Half-typed code only must not fail. A class is no handler.
        for (const QString broken : {"@app.route('/x'\ndef f(:\n", "@app.route(\n", "@\n", "@app.route('/x')\n"}) {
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
