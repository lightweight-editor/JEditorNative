#include "syntax/PytestFixtures.h"
#include "syntax/PythonIntentions.h"
#include "ui/CodeEditor.h"
#include "ui/PytestFixtureAssist.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <memory>

namespace {

void write(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(content);
}

const QByteArray kRootConftest = "import pytest\n"
                                 "\n"
                                 "@pytest.fixture(scope=\"session\")\n"
                                 "def db():\n"
                                 "    \"\"\"Root database.\"\"\"\n"
                                 "    return 1\n"
                                 "\n"
                                 "@pytest.fixture\n"
                                 "def shared():\n"
                                 "    return 2\n";

const QByteArray kTestsConftest = "import pytest\n"
                                  "\n"
                                  "@pytest.fixture\n"
                                  "def db(db):\n"
                                  "    return db\n";

const QByteArray kTestModule = "import pytest\n"
                               "\n"
                               "@pytest.fixture\n"
                               "def shared():\n"
                               "    return 3\n"
                               "\n"
                               "class TestThing:\n"
                               "    @pytest.fixture\n"
                               "    def shared(self):\n"
                               "        return 4\n"
                               "\n"
                               "    def test_class(self, shared, db):\n"
                               "        pass\n"
                               "\n"
                               "def test_module(shared, db, tmp_path):\n"
                               "    pass\n";

// 每個 fixture 寫成 "名稱@行 函式 scope [類別]" 方便比對 / Each fixture as "name@line function scope [class]".
QStringList describe(const QList<je::PytestFixture>& fixtures) {
    QStringList lines;
    for (const auto& fixture : fixtures) {
        lines.append(QStringLiteral("%1@%2 %3 %4 %5")
                         .arg(fixture.name)
                         .arg(fixture.line)
                         .arg(fixture.function, fixture.scope, fixture.className)
                         .trimmed());
    }
    return lines;
}

QStringList names(const QList<je::PytestProblem>& problems) {
    QStringList result;
    for (const auto& problem : problems) {
        result.append(problem.name);
    }
    return result;
}

int offsetOf(const QString& text, const QString& needle, int occurrence = 0) {
    qsizetype at = -1;
    for (int i = 0; i <= occurrence; ++i) {
        at = text.indexOf(needle, at + 1);
    }
    return static_cast<int>(at);
}

}  // namespace

class TestPytestFixtures : public QObject {
    Q_OBJECT

private slots:
    void init() { je::PytestFixtureCache::shared().clear(); }

    void readsFixturesWithOverridesScopesAndDocs() {
        const QString code = "import pytest\n"
                             "from pytest import fixture\n"
                             "@pytest.fixture(scope=\"module\", name=\"database\", autouse=True)\n"
                             "def make_db(tmp_path) -> int:\n"
                             "    \"\"\"Open the database.\n"
                             "\n"
                             "        Indented detail.\n"
                             "    \"\"\"\n"
                             "    return 1\n"
                             "@fixture\n"
                             "async def plain(): pass\n"
                             "class TestGroup:\n"
                             "    @pytest.fixture\n"
                             "    def grouped(self): pass\n"
                             "def helper(): pass\n";
        const auto module = je::readPytestModule(code, "conftest.py");
        QCOMPARE(describe(module.fixtures), QStringList({"database@3 make_db module", "plain@10 plain function",
                                                         "grouped@13 grouped function TestGroup"}));
        const auto& first = module.fixtures.first();
        QVERIFY(first.autouse);
        QCOMPARE(first.column, 4);
        QCOMPARE(first.signature, QString("def make_db(tmp_path) -> int"));
        QCOMPARE(first.doc, QString("Open the database.\n\nIndented detail."));
        QCOMPARE(module.fixtures.at(1).signature, QString("async def plain()"));
        QVERIFY(!module.opaque);
    }

    void tellsPytestDecoratorsFromForeignOnes() {
        const QString code = "import pytest as pt\n"
                             "from mylib import fixture\n"
                             "from pytest import fixture as fx\n"
                             "@pt.fixture\n"
                             "def a(): pass\n"
                             "@fixture\n"
                             "def b(): pass\n"
                             "@fx(name='renamed')\n"
                             "def c(): pass\n"
                             "@pytest_asyncio.fixture\n"
                             "async def d(): pass\n";
        QCOMPARE(describe(je::readPytestModule(code, "conftest.py").fixtures),
                 QStringList({"a@4 a function", "renamed@8 c function", "d@10 d function"}));
    }

    void opaqueModulesAreMarked() {
        QVERIFY(je::readPytestModule("pytest_plugins = ['x']\n", "conftest.py").opaque);
        QVERIFY(je::readPytestModule("from helpers import *\n", "conftest.py").opaque);
        QVERIFY(je::readPytestModule("def pytest_generate_tests(metafunc): pass\n", "conftest.py").opaque);
        QVERIFY(!je::readPytestModule("import os\n", "conftest.py").opaque);
    }

    void parameterAtFindsOnlyTestAndFixtureParameters() {
        const QString code = QString::fromUtf8(kTestModule) + "def helper(shared):\n    pass\n";
        const je::PythonTree tree = je::parsePython(code);
        const auto method = je::pytestParameterAt(tree.get(), code, offsetOf(code, "shared, db") + 2, "tests/test_a.py");
        QVERIFY(method);
        QCOMPARE(method->parameter.name, QString("shared"));
        QCOMPARE(method->function.className, QString("TestThing"));
        QVERIFY(method->function.test);
        const auto fixtureSelf = je::pytestParameterAt(tree.get(), code, offsetOf(code, "self):"), "tests/test_a.py");
        QVERIFY(!fixtureSelf);
        QVERIFY(!je::pytestParameterAt(tree.get(), code, offsetOf(code, "helper(shared") + 8, "tests/test_a.py"));
        // 一般模組裡的 test 函式不是測試 / A test function in an ordinary module is not a test.
        QVERIFY(!je::pytestParameterAt(tree.get(), code, offsetOf(code, "shared, db, tmp_path"), "app.py"));
        const auto definition = je::pytestFixtureDefinitionAt(tree.get(), code, offsetOf(code, "shared():") + 1, "t.py");
        QVERIFY(definition);
        QCOMPARE(definition->line, 3);
    }

    void closestFixtureWinsAndOverridesSkipThemselves() {
        QTemporaryDir dir;
        const QString root = dir.path();
        write(root + "/conftest.py", kRootConftest);
        write(root + "/tests/conftest.py", kTestsConftest);
        const QString test = root + "/tests/test_a.py";
        auto& cache = je::PytestFixtureCache::shared();
        const auto scope = je::pytestScope(test, root, je::readPytestModule(QString::fromUtf8(kTestModule), test), cache);
        QCOMPARE(je::conftestChain(test, root),
                 QStringList({QDir::cleanPath(root + "/tests/conftest.py"), QDir::cleanPath(root + "/conftest.py")}));
        QCOMPARE(je::resolvePytestFixture(scope, "shared", "TestThing")->line, 8);
        QCOMPARE(je::resolvePytestFixture(scope, "shared", {})->line, 3);
        const auto db = je::resolvePytestFixture(scope, "db", {});
        QCOMPARE(QFileInfo(db->file).absoluteFilePath(), QFileInfo(root + "/tests/conftest.py").absoluteFilePath());
        QVERIFY(je::resolvePytestFixture(scope, "tmp_path", {})->isBuiltin());
        QVERIFY(!je::resolvePytestFixture(scope, "nothing", {}));

        const QString inner = root + "/tests/conftest.py";
        const auto innerScope = je::pytestScope(inner, root, cache.module(inner), cache);
        const auto outer = je::resolvePytestFixture(innerScope, "db", {}, 3);
        QCOMPARE(QFileInfo(outer->file).absoluteFilePath(), QFileInfo(root + "/conftest.py").absoluteFilePath());
        QCOMPARE(outer->scope, QString("session"));

        const auto candidates = je::pytestCandidates(scope, "TestThing");
        QCOMPARE(candidates.first().line, 8);
        QCOMPARE(std::count_if(candidates.cbegin(), candidates.cend(), [](const auto& f) { return f.name == "db"; }), 1);
        const QString text = je::describePytestFixture(*outer, root);
        QVERIFY(text.startsWith("@pytest.fixture(scope=\"session\")\ndef db()"));
        QVERIFY(text.contains("conftest.py:4"));
        QVERIFY(text.endsWith("Root database."));
    }

    void cacheFollowsTheFileOnDisk() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/conftest.py";
        write(path, "import pytest\n@pytest.fixture\ndef a(): pass\n");
        auto& cache = je::PytestFixtureCache::shared();
        QCOMPARE(cache.module(path).fixtures.size(), 1);
        write(path, "import pytest\n@pytest.fixture\ndef a(): pass\n@pytest.fixture\ndef b(): pass\n");
        QCOMPARE(cache.module(path).fixtures.size(), 2);
        // 已開啟的檔案用未存檔的內容 / An open file uses its unsaved text.
        const QHash<QString, QString> buffers{{je::pathKey(path), "x = 1\n"}};
        QVERIFY(cache.module(path, buffers).fixtures.isEmpty());
    }

    void parameterSlotsAreFoundInIncompleteCode() {
        const QString code = "def test_a(tmp_path, mo";
        const auto slot = je::pytestParameterSlot(code, static_cast<int>(code.size()), "tests/test_a.py");
        QVERIFY(slot);
        QCOMPARE(slot->start, static_cast<int>(code.size()) - 2);
        QCOMPARE(slot->present, QStringList({"tmp_path"}));
        QVERIFY(!je::pytestParameterSlot("def test_a(x=foo(mo", 19, "tests/test_a.py"));
        QVERIFY(!je::pytestParameterSlot(code, static_cast<int>(code.size()), "app.py"));
        QVERIFY(!je::pytestParameterSlot("def helper(", 11, "tests/test_a.py"));
        const QString method = "class TestX:\n    def test_m(";
        QVERIFY(!je::pytestParameterSlot(method, static_cast<int>(method.size()), "tests/test_a.py"));
        const QString second = method + "self, ";
        QCOMPARE(je::pytestParameterSlot(second, static_cast<int>(second.size()), "tests/test_a.py")->className,
                 QString("TestX"));
        const QString fixture = "@pytest.fixture(\n    name=\"renamed\",\n)\ndef impl(req";
        const auto own = je::pytestParameterSlot(fixture, static_cast<int>(fixture.size()), "conftest.py");
        QVERIFY(own);
        QCOMPARE(own->ownFixture, QString("renamed"));
    }

    void usagesFollowResolution() {
        QTemporaryDir dir;
        const QString root = dir.path();
        write(root + "/conftest.py", kRootConftest);
        write(root + "/tests/conftest.py", kTestsConftest);
        write(root + "/tests/test_a.py", kTestModule);
        write(root + "/other/test_c.py", "def test_root(db):\n    pass\n");
        auto& cache = je::PytestFixtureCache::shared();
        const auto target = cache.module(root + "/conftest.py").fixtures.first();
        const std::atomic_bool cancel{false};
        const auto usages = je::pytestFixtureUsages(
            target, root, {"conftest.py", "tests/conftest.py", "tests/test_a.py", "other/test_c.py"}, {}, cache, cancel);
        QStringList found;
        for (const auto& usage : usages) {
            found.append(QStringLiteral("%1:%2:%3")
                             .arg(QDir(root).relativeFilePath(usage.path))
                             .arg(usage.range.start.line)
                             .arg(usage.range.start.character));
        }
        QCOMPARE(found, QStringList({"tests/conftest.py:3:7", "other/test_c.py:0:14"}));
    }

    void unknownFixturesAreReportedConservatively() {
        QTemporaryDir dir;
        const QString root = dir.path();
        const QString code = "import pytest\n"
                             "from unittest import mock\n"
                             "from helpers import helper_fixture\n"
                             "@pytest.mark.parametrize(\"value, other\", [(1, 2)])\n"
                             "def test_param(value, other, missing):\n"
                             "    pass\n"
                             "@pytest.mark.usefixtures(\"used\")\n"
                             "def test_use(used, tmp_path, mocker, helper_fixture, unknown_two=3):\n"
                             "    pass\n"
                             "@mock.patch(\"os.getcwd\")\n"
                             "def test_patched(getcwd):\n"
                             "    pass\n"
                             "def helper(not_a_fixture):\n"
                             "    pass\n"
                             "class TestGroup:\n"
                             "    def test_method(self, absent):\n"
                             "        pass\n"
                             "class TestBase(object):\n"
                             "    def test_inherited(self, maybe):\n"
                             "        pass\n";
        const QString test = root + "/test_x.py";
        auto& cache = je::PytestFixtureCache::shared();
        const auto problems = je::unknownPytestFixtures(code, test, root, cache);
        QCOMPARE(names(problems), QStringList({"missing", "absent"}));
        QCOMPARE(problems.first().line, 4);
        QCOMPARE(problems.first().column, 29);
        QCOMPARE(problems.first().length, 7);
        QVERIFY(je::unknownPytestFixtures(code, root + "/app.py", root, cache).isEmpty());

        // 未知的外掛可能提供任何 fixture / An unknown plugin may provide any fixture.
        write(root + "/requirements-dev.txt", "pytest-cov>=4\npytest-somethingelse==1.0\n");
        QVERIFY(je::unknownPytestFixtures(code, test, root, cache).isEmpty());
        write(root + "/requirements-dev.txt", "pytest-cov>=4\npytest_mock\n");
        QCOMPARE(names(je::unknownPytestFixtures(code, test, root, cache)), QStringList({"missing", "absent"}));
        write(root + "/conftest.py", "pytest_plugins = ['plugin']\n");
        QVERIFY(je::unknownPytestFixtures(code, test, root, cache).isEmpty());
    }

    void editorRequestsResolveOnAWorkerAndHonourTheirContext() {
        QTemporaryDir dir;
        const QString root = dir.path();
        write(root + "/conftest.py", kRootConftest);
        write(root + "/tests/conftest.py", kTestsConftest);
        je::CodeEditor editor;
        editor.setFilePath(root + "/tests/test_a.py");
        editor.setLanguage("python");
        editor.setPlainText(QString::fromUtf8(kTestModule));
        const QString code = editor.toPlainText();

        QObject context;
        std::optional<je::PytestFixture> resolved;
        bool answered = false;
        QVERIFY(je::requestPytestFixture(&editor, root, offsetOf(code, "shared, db, tmp_path"), &context,
                                         [&](const std::optional<je::PytestFixture>& found) {
            resolved = found;
            answered = true;
        }));
        QTRY_VERIFY(answered);
        QCOMPARE(resolved->line, 3);
        QVERIFY(!je::requestPytestFixture(&editor, root, offsetOf(code, "import"), &context, [](const auto&) {}));

        const int caret = offsetOf(code, "tmp_path") + 3;
        const auto slot = je::pytestCompletionSlot(&editor, caret);
        QVERIFY(slot);
        QJsonArray items;
        je::requestPytestCompletions(&editor, root, *slot, &context, [&](const QJsonArray& found) { items = found; });
        QTRY_VERIFY(!items.isEmpty());
        QStringList labels;
        for (const auto& item : std::as_const(items)) {
            labels.append(item.toObject().value("label").toString());
        }
        QVERIFY(labels.contains("tmp_path_factory") && labels.contains("monkeypatch"));
        QVERIFY(!labels.contains("shared") && !labels.contains("db"));
        // 最近的在前：模組與 conftest 的都已在參數列裡，接著是內建的 / Nearest first: the module's and conftest's are
        // already parameters, so the built-ins follow.
        QCOMPARE(labels.first(), QString("tmp_path"));
        QCOMPARE(items.first().toObject().value("detail").toString(), QString("pytest"));

        // 情境物件消失後不回呼 / No callback once the context is gone.
        auto gone = std::make_unique<QObject>();
        bool called = false;
        je::requestPytestFixture(&editor, root, offsetOf(code, "shared, db, tmp_path"), gone.get(),
                                 [&](const auto&) { called = true; });
        gone.reset();
        QTest::qWait(200);
        QVERIFY(!called);
    }
};

QTEST_MAIN(TestPytestFixtures)
#include "test_pytest_fixtures.moc"
