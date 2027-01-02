// 審查提示的規則：該提醒的提醒，只是移動或改名路徑的不誤報。
// The rules behind the review hints: flag what deserves a look, and stay quiet about what only moved.
#include "core/Checkpoints.h"
#include "core/Review.h"
#include "core/ReviewHints.h"

#include "GitFixture.h"

#include <QDir>

using Kind = je::ReviewHint::Kind;

namespace {

QList<je::DiffHunk> changesOf(const QString& before, const QString& after) {
    je::ReviewFile file;
    file.hunks = je::reviewHunks(QStringLiteral("f"), before, after);
    return je::ranges(file);
}

QList<je::ReviewHint> textHints(const QString& path, const QString& before, const QString& after) {
    return je::textHints(path, before, after, changesOf(before, after));
}

je::Diagnostic problem(int line, const QString& message, je::DiagnosticSeverity severity = je::DiagnosticSeverity::Error) {
    je::Diagnostic result;
    result.range.start.line = result.range.end.line = line;
    result.severity = severity;
    result.message = message;
    return result;
}

}  // namespace

class TestReviewHints : public QObject {
    Q_OBJECT

    QTemporaryDir store_;

private slots:
    void settingsThatRunOrInstallThings_data() {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::addColumn<QList<int>>("kinds");
        QTest::addColumn<int>("line");
        const auto row = [](const char* name, const char* path, const char* before, const char* after, const QList<Kind>& kinds, int line = 0) {
            QList<int> numbers;
            for (const Kind kind : kinds) {
                numbers.append(static_cast<int>(kind));
            }
            QTest::newRow(name) << QString::fromLatin1(path) << QString::fromLatin1(before) << QString::fromLatin1(after) << numbers << line;
        };
        row("workflow", ".github/workflows/ci.yml", "a\nb\n", "a\nc\n", {Kind::Automation}, 1);
        row("gitlab", ".gitlab-ci.yml", "a\n", "b\n", {Kind::Automation});
        row("pre-commit", ".pre-commit-config.yaml", "a\n", "b\n", {Kind::Automation});
        row("an ordinary yaml file", "docs/ci.yml", "a\n", "b\n", {});
        row("requirements", "requirements-dev.txt", "a\n", "a\nb\n", {Kind::Dependencies}, 1);
        row("requirements folder", "requirements/base.txt", "a\n", "b\n", {Kind::Dependencies});
        row("lock file", "uv.lock", "a\n", "b\n", {Kind::Dependencies});
        row("a text file", "notes/requirement.md", "a\n", "b\n", {});
        const char* project = "[project]\nname = 'x'\nversion = '1'\ndependencies = [\n    'a',\n]\n\n[tool.ruff]\nline-length = 100\n";
        row("pyproject version", "pyproject.toml", project, "[project]\nname = 'x'\nversion = '2'\ndependencies = [\n    'a',\n]\n\n[tool.ruff]\nline-length = 100\n", {});
        row("pyproject linter", "pyproject.toml", project, "[project]\nname = 'x'\nversion = '1'\ndependencies = [\n    'a',\n]\n\n[tool.ruff]\nline-length = 120\n", {});
        row("pyproject added", "pyproject.toml", project, "[project]\nname = 'x'\nversion = '1'\ndependencies = [\n    'a',\n    'b',\n]\n\n[tool.ruff]\nline-length = 100\n", {Kind::Dependencies}, 5);
        row("pyproject removed", "pyproject.toml", project, "[project]\nname = 'x'\nversion = '1'\ndependencies = [\n]\n\n[tool.ruff]\nline-length = 100\n", {Kind::Dependencies}, 4);
        row("poetry group", "pyproject.toml", "[tool.poetry.group.dev.dependencies]\na = '1'\n", "[tool.poetry.group.dev.dependencies]\na = '2'\n", {Kind::Dependencies}, 1);
        row("setup.cfg", "setup.cfg", "[options]\ninstall_requires =\n    a\n", "[options]\ninstall_requires =\n    a\n    b\n", {Kind::Dependencies}, 3);
        row("pinned requirement", "setup.cfg", "[options]\ninstall_requires =\n    a==1\n", "[options]\ninstall_requires =\n    a==2\n", {Kind::Dependencies}, 2);
        row("colon separator", "setup.cfg", "[options]\npython_requires: >=3.10\n", "[options]\npython_requires: >=3.11\n", {Kind::Dependencies}, 1);
        row("unrelated option", "setup.cfg", "[options]\ninstall_requires = a\nzip_safe: true\n", "[options]\ninstall_requires = a\nzip_safe: false\n", {});
        row("indented key", "pyproject.toml", "[project]\n  dependencies = ['a']\n", "[project]\n  dependencies = ['b']\n", {Kind::Dependencies}, 1);
        row("quoted key", "pyproject.toml", "[project]\n\"requires-python\" = '>=3.10'\n", "[project]\n\"requires-python\" = '>=3.11'\n", {Kind::Dependencies}, 1);
        row("quoted table", "pyproject.toml", "[\"project\"]\ndependencies = ['x']\n", "[\"project\"]\ndependencies = ['y']\n", {Kind::Dependencies}, 1);
        row("dotted key", "pyproject.toml", "project . 'dependencies' = ['x']\n", "project . 'dependencies' = ['y']\n", {Kind::Dependencies});
        row("literal dot", "pyproject.toml", "\"project.dependencies\" = ['x']\n", "\"project.dependencies\" = ['y']\n", {});
        row("pin inside list", "pyproject.toml", "[project]\ndependencies = [\n 'a==1'\n]\n", "[project]\ndependencies = [\n 'a==2'\n]\n", {Kind::Dependencies}, 2);
        row("after dependencies", "pyproject.toml", "[project]\ndependencies = []\n  name = 'a'\n", "[project]\ndependencies = []\n  name = 'b'\n", {});
        row("comment in a list", "pyproject.toml", "[project]\ndependencies = [\n  # note\n  'a'\n]\n", "[project]\ndependencies = [\n  # edited\n  'a'\n]\n", {});
        row("later hunk", "pyproject.toml", "[project]\nname = 'a'\nversion = '1'\n  dependencies = [\n    'x'\n  ]\n",
            "[project]\nname = 'b'\nversion = '1'\n  dependencies = [\n    'y'\n  ]\n", {Kind::Dependencies}, 4);
        row("package.json", "web/package.json", "{\n  \"scripts\": {\n    \"a\": \"1\"\n  },\n  \"devDependencies\": {\n    \"b\": \"1\"\n  }\n}\n",
            "{\n  \"scripts\": {\n    \"a\": \"1\"\n  },\n  \"devDependencies\": {\n    \"b\": \"2\"\n  }\n}\n", {Kind::Dependencies}, 5);
        row("package.json scripts", "web/package.json", "{\n  \"scripts\": {\n    \"a\": \"1\"\n  },\n  \"devDependencies\": {\n    \"b\": \"1\"\n  }\n}\n",
            "{\n  \"scripts\": {\n    \"a\": \"2\"\n  },\n  \"devDependencies\": {\n    \"b\": \"1\"\n  }\n}\n", {});
    }

    void settingsThatRunOrInstallThings() {
        QFETCH(QString, path);
        QFETCH(QString, before);
        QFETCH(QString, after);
        QFETCH(int, line);
        const QList<je::ReviewHint> hints = textHints(path, before, after);
        QFETCH(QList<int>, kinds);
        QCOMPARE(hints.size(), kinds.size());
        for (qsizetype i = 0; i < hints.size(); ++i) {
            const auto& hint = hints.at(i);
            QCOMPARE(static_cast<int>(hint.kind), kinds.at(i));
            QCOMPARE(hint.line, line);
            QVERIFY(!hint.text.isEmpty());
        }
    }

    void packageDependencyChanges_data() {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::addColumn<int>("line");
        QTest::newRow("compact manifest") << R"({"dependencies":{"a":"1"}})" << R"({"dependencies":{"a":"2"}})" << 0;
        QTest::newRow("after the closing brace") << "{\n \"dependencies\": {\"a\":\"1\"},\n \"version\":\"1\"\n}"
                                                << "{\n \"dependencies\": {\"a\":\"1\"},\n \"version\":\"2\"\n}" << -1;
        QTest::newRow("same line as a version") << R"({"version":"1","dependencies":{"a":"1"}})"
                                                << R"({"version":"2","dependencies":{"a":"1"}})" << -1;
        QTest::newRow("nested metadata") << "{\n \"metadata\": {\n  \"dependencies\": {\"a\":\"1\"}\n }\n}"
                                         << "{\n \"metadata\": {\n  \"dependencies\": {\"a\":\"2\"}\n }\n}" << -1;
        QTest::newRow("format only") << R"({"devDependencies":{"a":"1","b":"2"}})"
                                     << "{\n \"devDependencies\": {\n  \"b\":\"2\",\n  \"a\":\"1\"\n }\n}" << -1;
        QTest::newRow("remove a group") << "{\n \"name\":\"app\",\n \"peerDependencies\": {\"a\":\"1\"}\n}"
                                        << "{\n \"name\":\"app\"\n}" << 1;
        QTest::newRow("two edits in a hunk") << "{\n \"name\":\"app\",\n \"optionalDependencies\": {\"a\":\"1\"}\n}"
                                             << "{\n \"name\":\"lib\",\n \"optionalDependencies\": {\"a\":\"2\"}\n}" << 2;
        QTest::newRow("bundled array") << "{\n \"bundledDependencies\": [\n  \"a\"\n ]\n}"
                                       << "{\n \"bundledDependencies\": [\n  \"b\"\n ]\n}" << 2;
        QTest::newRow("key on its own line") << "{\n \"scripts\":\n  {\"a\":\"1\"}\n}"
                                             << "{\n \"devDependencies\":\n  {\"a\":\"1\"}\n}" << 1;
        QTest::newRow("earlier unrelated edit") << "{\n \"version\":\"1\",\n \"dependencies\": {\n  \"a\":\"1\"\n }\n}"
                                                << "{\n \"version\":\"2\",\n \"dependencies\": {\n  \"a\":\"2\"\n }\n}" << 3;
    }

    void packageDependencyChanges() {
        QFETCH(QString, before);
        QFETCH(QString, after);
        QFETCH(int, line);
        const auto hints = textHints("web/package.json", before, after);
        QCOMPARE(hints.size(), line < 0 ? 0 : 1);
        if (line >= 0) {
            QCOMPARE(hints.first().kind, Kind::Dependencies);
            QCOMPARE(hints.first().line, line);
        }
    }

    void testsThatAreNewlySkipped_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<bool>("skips");
        QTest::newRow("mark") << "@pytest.mark.skip(reason='slow')" << true;
        QTest::newRow("skipif") << "    @pytest.mark.skipif(True, reason='x')" << true;
        QTest::newRow("xfail") << "@pytest.mark.xfail" << true;
        QTest::newRow("call") << "    pytest.skip('later')" << true;
        QTest::newRow("unittest") << "@unittest.skipUnless(x, 'y')" << true;
        QTest::newRow("skipTest") << "        self.skipTest('x')" << true;
        QTest::newRow("raise skip") << "    raise unittest.SkipTest('later')" << true;
        QTest::newRow("imported skip") << "    raise SkipTest" << true;
        QTest::newRow("catch skip") << "except unittest.SkipTest:" << false;
        QTest::newRow("other exception") << "raise SkipTestError()" << false;
        QTest::newRow("exception class") << "reason = unittest.SkipTest('later')" << false;
        QTest::newRow("similar name") << "unittest.skipper()" << false;
        QTest::newRow("module mark") << "pytestmark = pytest.mark.skip" << true;
        QTest::newRow("ordinary code") << "skipped = line.skip(3)" << false;
        QTest::newRow("a word") << "text = 'skip this'" << false;
        QTest::newRow("comment") << "# pytest.skip('later')" << false;
        QTest::newRow("string") << "example = '@pytest.mark.skip'" << false;
        QTest::newRow("after a string") << "name = '#'; pytest.skip(name)" << true;
        QTest::newRow("matrix operator") << "result = 'value' @skip" << false;
    }

    void testsThatAreNewlySkipped() {
        QFETCH(QString, line);
        QFETCH(bool, skips);
        const QString before = QStringLiteral("import pytest\n\ndef test_a():\n    pass\n");
        const QString after = QStringLiteral("import pytest\n\n") + line + QStringLiteral("\ndef test_a():\n    pass\n");
        const QList<je::ReviewHint> hints = textHints(QStringLiteral("tests/test_a.py"), before, after);
        QCOMPARE(hints.size(), skips ? 1 : 0);
        if (skips) {
            QCOMPARE(hints.first().kind, Kind::SkippedTest);
            QCOMPARE(hints.first().line, 2);
            // 只改縮排的不算新的 / One that was only indented is not new.
            QVERIFY(textHints(QStringLiteral("tests/test_a.py"), after, before + QStringLiteral("if x:\n    ") + line.trimmed() + u'\n').size() <= 1);
            QCOMPARE(textHints(QStringLiteral("tests/test_a.py"), after, QString(after).replace(line, QStringLiteral("  ") + line.trimmed())).size(), 0);
        }
    }

    void optionalImportsAndCollection_data() {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("code");
        QTest::addColumn<QString>("reason");
        const QString conditional = QStringLiteral("Skips tests if an import fails: ");
        const QString excluded = QStringLiteral("May exclude tests from pytest collection: ");
        QTest::newRow("optional module") << "conftest.py" << "db = pytest.importorskip('db')" << conditional;
        QTest::newRow("optional after a string") << "test_api.py" << "x = '#'; pytest.importorskip ('api')" << conditional;
        QTest::newRow("module") << "test_api.py" << "__test__ = False" << excluded;
        QTest::newRow("class") << "tests/api.py" << "    __test__=False" << excluded;
        QTest::newRow("method") << "api_test.py" << "TestAPI.test_read.__test__ = False" << excluded;
        QTest::newRow("comparison") << "test_api.py" << "assert __test__ == False" << QString();
        QTest::newRow("enabled") << "test_api.py" << "__test__ = True" << QString();
        QTest::newRow("expression") << "test_api.py" << "__test__ = False or enabled" << QString();
        QTest::newRow("non-test") << "api.py" << "__test__ = False" << QString();
        QTest::newRow("type stub") << "test_api.pyi" << "__test__ = False" << QString();
        QTest::newRow("different attribute") << "test_api.py" << "test_api.not__test__ = False" << QString();
        QTest::newRow("not pytest") << "tests/api.py" << "app.importorskip('api')" << QString();
        QTest::newRow("same field name") << "tests/api.py" << "obj.pytest.importorskip('api')" << QString();
        QTest::newRow("not called") << "test_api.py" << "loader = pytest.importorskip" << QString();
        QTest::newRow("comment") << "test_api.py" << "# pytest.importorskip('api')" << QString();
        QTest::newRow("string") << "test_api.py" << "example = '__test__ = False'" << QString();
    }

    void optionalImportsAndCollection() {
        QFETCH(QString, path);
        QFETCH(QString, code);
        QFETCH(QString, reason);
        const QString before = QStringLiteral("import pytest\n");
        const QString after = before + code + QStringLiteral("  # explain why\n");
        const auto hints = textHints(path, before, after);
        QCOMPARE(hints.size(), reason.isEmpty() ? 0 : 1);
        if (!reason.isEmpty()) {
            QCOMPARE(hints.front().line, 1);
            QCOMPARE(hints.front().text, reason + code.trimmed());
            QVERIFY(textHints(path, after, before).isEmpty());
            QVERIFY(textHints(path, after, before + code + u'\n').isEmpty());
        }
    }

    void hintsAlongsideDiagnosticDirectives() {
        const QString before = QStringLiteral("example = '''\nold\n'''\n");
        const QString after = QStringLiteral("example = '''\n__test__ = False\npytest.importorskip('db')\n'''\n"
                                             "db = pytest.importorskip('db')  # noqa: F401\n"
                                             "test_cart.__test__ = False  # type: ignore\n");
        const auto hints = textHints("tests/test_cart.py", before, after);
        QCOMPARE(hints.size(), 4);
        QCOMPARE(hints.at(0).kind, Kind::OptionalImport);
        QCOMPARE(hints.at(0).line, 4);
        QCOMPARE(hints.at(1).kind, Kind::SuppressedDiagnostic);
        QCOMPARE(hints.at(2).kind, Kind::ExcludedTest);
        QCOMPARE(hints.at(2).line, 5);
        QCOMPARE(hints.at(3).kind, Kind::SuppressedDiagnostic);
    }

    void pythonDirectives_data() {
        QTest::addColumn<QString>("directive");
        QTest::newRow("lint") << "# noqa: F401, F841";
        QTest::newRow("all") << "# NOQA";
        QTest::newRow("type") << "# type: ignore[attr-defined]";
        QTest::newRow("pyright") << "# pyright: ignore[reportAssignmentType]";
        QTest::newRow("ruff") << "# ruff: noqa: E501";
        QTest::newRow("flake8") << "# flake8: noqa";
    }

    void pythonDirectives() {
        QFETCH(QString, directive);
        const QString before = QStringLiteral("import x\n");
        const QString after = directive + QStringLiteral("  # explanation\nimport x\n");
        const auto hints = textHints("module.py", before, after);
        QCOMPARE(hints.size(), 1);
        QCOMPARE(hints.first().kind, Kind::SuppressedDiagnostic);
        QCOMPARE(hints.first().line, 0);
        QCOMPARE(hints.first().text, QStringLiteral("Suppresses diagnostics: ") + directive);
        QVERIFY(textHints("module.py", after, before).isEmpty());
        QVERIFY(textHints("example.md", before, after).isEmpty());
    }

    void onlyNewSuppressionsInEachChange() {
        const QString before = QStringLiteral("x = 1  # noqa: F841\ny = 2  # type: ignore[attr-defined]\n");
        const QString after = QStringLiteral("x = 3  # noqa: F841  # reason\ny = 4  # type: ignore\nz = 5  # noqa: F841\n");
        const auto hints = textHints("module.pyi", before, after);
        QCOMPARE(hints.size(), 2);
        QCOMPARE(hints[0].line, 1);
        QCOMPARE(hints[1].line, 2);
        QCOMPARE(hints[1].text, QStringLiteral("Suppresses diagnostics: # noqa: F841"));
    }

    void pythonExamplesAreNotInstructions() {
        const QString before = QStringLiteral("doc = '''\nold\n'''\n");
        const QString after = QStringLiteral("doc = '''\npytest.skip('x')  # noqa\n'''\n"
                                             "example = \"escaped \\\" # type: ignore\"\n"
                                             "# noqa_example\n# type: ignored\n"
                                             "result = '#'  # pyright: ignore\n");
        const auto hints = textHints("module.py", before, after);
        QCOMPARE(hints.size(), 1);
        QCOMPARE(hints.first().line, 6);
        QCOMPARE(hints.first().text, QStringLiteral("Suppresses diagnostics: # pyright: ignore"));
    }

    void combinedDirectives() {
        const auto hints = textHints("module.py", "x = 1  # noqa\n", "x = 1  # type: ignore  # noqa\n");
        QCOMPARE(hints.size(), 1);
        QCOMPARE(hints.first().text, QStringLiteral("Suppresses diagnostics: # type: ignore"));
    }

    void testsThatAreGone() {
        const QString before = QStringLiteral("class TestA:\n    def test_one(self):\n        pass\n\n    def test_two(self):\n        pass\n\n\nclass TestB:\n    def test_one(self):\n        pass\n\n\ndef test_three():\n    pass\n");
        const auto lost = [&before](const QString& after) {
            QStringList names;
            for (const auto& test : je::testChanges(QStringLiteral("tests/a.py"), QStringLiteral("tests/a.py"), before, after, changesOf(before, after)).lost) {
                names.append(test.name + u'@' + QString::number(test.line));
            }
            return names;
        };
        QCOMPARE(lost(before), QStringList());
        QCOMPARE(lost(QString(before).replace(QStringLiteral("    def test_two(self):\n        pass\n\n\n"), QStringLiteral("\n"))), QStringList{"TestA::test_two@4"});
        QCOMPARE(lost(QString(before).replace(QStringLiteral("def test_three"), QStringLiteral("# def test_three"))), QStringList{"test_three@13"});
        // 同名的還在另一個類別，不見的是這一個 / The same name lives on in another class; this one is gone.
        QCOMPARE(lost(QString(before).replace(QStringLiteral("class TestB:\n    def test_one(self):\n        pass\n\n\n"), QString())), QStringList{"TestB::test_one@8"});
        // 類別改名、測試換位置都不算 / A renamed class or a test in another place is not a loss.
        const QString renamed = QString(before).replace(QStringLiteral("TestA"), QStringLiteral("TestAll"));
        const auto moved = je::testChanges("tests/a.py", "tests/a.py", before, renamed, changesOf(before, renamed));
        QVERIFY(je::lostTestHints({moved}).first().isEmpty());
        QCOMPARE(lost(QStringLiteral("def test_three():\n    pass\n\n\n") + QString(before).remove(QStringLiteral("\n\ndef test_three():\n    pass\n"))), QStringList());
        QCOMPARE(lost(QString(before).replace(QStringLiteral("def test_three"), QStringLiteral("async def test_three"))), QStringList());
    }

    void theSameMethodInAnotherStoreCannotHideADeletion() {
        const QString path = QStringLiteral("test_stores.py");
        const QString north = QStringLiteral("class Test北區:\n    class Test門市:\n");
        const QString limit = QStringLiteral("        def test_免運(self): assert shipping(50) == 0\n");
        const QString small = QStringLiteral("        def test_小額(self): assert shipping(30) == 5\n");
        const QString south = QStringLiteral("class Test南區:\n    class Test門市:\n        def test_免運(self): assert shipping(60) == 0\n");
        const auto before = north + limit + small + south;
        const auto after = north + small + south;
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(delta.lost.size(), 1);
        QCOMPARE(delta.lost.first().name, QStringLiteral("Test北區::Test門市::test_免運"));
        QCOMPARE(delta.lost.first().line, 2);
        QVERIFY(delta.gained.isEmpty());
        const QString renamed = QString(before).replace(QStringLiteral("Test北區"), QStringLiteral("Test西區"));
        const auto moved = je::testChanges(path, path, before, renamed, changesOf(before, renamed));
        QVERIFY(je::lostTestHints({moved}).first().isEmpty());
        const auto restored = je::testChanges(path, path, after, before, changesOf(after, before));
        QCOMPARE(restored.gained, QStringList{QStringLiteral("Test北區::Test門市::test_免運")});
        QVERIFY(je::lostTestHints({delta, restored}).first().isEmpty());
    }

    void repeatedDeclarationsDoNotReplaceAnotherTest() {
        const QString path = QStringLiteral("test_stores.py");
        const QString first = QStringLiteral("class TestFirst:\n    def test_fee(self): pass\n");
        const QString second = QStringLiteral("class TestSecond:\n    def test_fee(self): pass\n");
        const QString before = first + second;
        const QString after = second + QStringLiteral("    def test_fee(self): pass\n");
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(delta.lost.size(), 1);
        QCOMPARE(delta.lost.first().name, QStringLiteral("TestFirst::test_fee"));
        QVERIFY(delta.gained.isEmpty());
    }

    void countOnlyTheLastDefinitionOfEachPythonName() {
        const QString path = QStringLiteral("test_prices.py");
        const QString text = QStringLiteral("def test_Ａ(): pass\ndef test_B(): pass\nasync def test_A(): pass\n");
        const auto added = je::testChanges(path, path, {}, text, changesOf({}, text));
        QCOMPARE(added.gained.size(), 2);
        const auto removed = je::testChanges(path, path, text, {}, changesOf(text, {}));
        QCOMPARE(removed.lost.size(), 2);
        QCOMPARE(removed.lost.first().name, QStringLiteral("test_B"));
        QCOMPARE(removed.lost.last().name, QStringLiteral("test_A"));
    }

    void classRedefinition_data() {
        QTest::addColumn<QString>("replacement");
        QTest::addColumn<bool>("replaces");
        QTest::newRow("new methods") << QStringLiteral("class TestShop:\n    def test_receipt(self): pass\n") << true;
        QTest::newRow("empty class") << QStringLiteral("class TestShop: pass\n") << true;
        QTest::newRow("normalized name") << QStringLiteral("class TestＳhop( ) : pass\n") << true;
        QTest::newRow("empty multiline bases") << QStringLiteral("class TestShop(\n): pass\n") << true;
        QTest::newRow("commented out base") << QStringLiteral("class TestShop(  # old base\n\n    # TestShop,\n): pass\n") << true;
        QTest::newRow("joined name and colon") << QStringLiteral("class \\\r\n    TestＳhop(\r\n) \\\r\n    : pass\r\n") << true;
        QTest::newRow("inherits earlier class") << QStringLiteral("class TestShop(TestShop): pass\n") << false;
        QTest::newRow("base after a comment") << QStringLiteral("class TestShop(  # ): \\\n    TestShop,\n): pass\n") << false;
        QTest::newRow("conditional") << QStringLiteral("if enabled:\n    class TestShop: pass\n") << false;
        QTest::newRow("other parent") << QStringLiteral("class TestNorth:\n    class TestShop: pass\n") << false;
    }

    void classRedefinition() {
        QFETCH(QString, replacement);
        QFETCH(bool, replaces);
        const QString path = QStringLiteral("test_shop.py");
        const QString original = QStringLiteral("class TestShop:\n    def test_fee(self): pass\n");
        const QString unrelated = QStringLiteral("class TestOther:\n    def test_receipt(self): pass\n");
        const auto before = original + unrelated;
        const auto after = before + replacement;
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(delta.lost.size(), replaces ? 1 : 0);
        if (replaces) {
            QCOMPARE(delta.lost.first().name, QStringLiteral("TestShop::test_fee"));
            QCOMPARE(delta.lost.first().line, 1);
            const auto restored = je::testChanges(path, path, after, before, changesOf(after, before));
            QCOMPARE(restored.gained, QStringList{QStringLiteral("TestShop::test_fee")});
        }
    }

    void aPlainClassCanReplaceBothAnOriginalAndItsSubclass() {
        const QString path = QStringLiteral("test_shop.py");
        const QString before = QStringLiteral("class TestShop:\n    def test_fee(self): pass\n"
                                              "class TestStore:\n    def test_store(self): pass\n"
                                              "class TestShop(TestShop):\n    def test_delivery(self): pass\n");
        const auto after = before + QStringLiteral("class TestShop: pass\nclass TestShop: pass\n");
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(delta.lost.size(), 2);
        QCOMPARE(delta.lost.first().name, QStringLiteral("TestShop::test_fee"));
        QCOMPARE(delta.lost.last().name, QStringLiteral("TestShop::test_delivery"));
        QVERIFY(delta.gained.isEmpty());
    }

    void replacingANestedClassLeavesItsSiblingsAlone() {
        const QString path = QStringLiteral("test_regions.py");
        const QString shop = QStringLiteral("    class TestShop:\n        class TestWeb:\n            def test_fee(self): pass\n");
        const auto before = QStringLiteral("class TestNorth:\n") + shop + QStringLiteral("class TestSouth:\n") + shop;
        const auto after = before + QStringLiteral("    class TestShop:\n        def test_receipt(self): pass\n");
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(delta.lost.size(), 1);
        QCOMPARE(delta.lost.first().name, QStringLiteral("TestSouth::TestShop::TestWeb::test_fee"));
        QCOMPARE(delta.gained, QStringList{QStringLiteral("TestSouth::TestShop::test_receipt")});
    }

    void classNamesFollowTheEnclosingBlocks() {
        const QString path = QStringLiteral("test_blocks.py");
        const QString before = QStringLiteral(
            "class TestＡ:\n"
            "    class TestOnline:\n"
            "        class TestCart:\n"
            "            def test_fee(self): pass\n"
            "        def test_order(self): pass\n"
            "    class TestStore:\n"
            "        def test_coupon(self): pass\n"
            "    if enabled:\n"
            "        def test_payment(self): pass\n"
            "    def helper(self):\n"
            "        class TestLocal:\n"
            "            def test_internal(self): pass\n"
            "    def test_receipt(self): pass\n"
            "def test_refund(): pass\n");
        const auto delta = je::testChanges(path, path, before, {}, changesOf(before, {}));
        QStringList names;
        for (const auto& test : delta.lost) {
            names.append(test.name);
        }
        const QStringList expected{
            QStringLiteral("TestA::TestOnline::TestCart::test_fee"), QStringLiteral("TestA::TestOnline::test_order"),
            QStringLiteral("TestA::TestStore::test_coupon"), QStringLiteral("TestA::test_payment"),
            QStringLiteral("TestA::test_receipt"), QStringLiteral("test_refund")};
        QCOMPARE(names, expected);
    }

    void unicodeTestNamesStayDistinct() {
        const QString path = QStringLiteral("tests/test_order.py");
        const QString head = QStringLiteral("class Test結帳:\n");
        const QString limit = QStringLiteral("    def test_免運(self):\n        assert 50 >= 50\n\n");
        const QString discount = QStringLiteral("    def test_折扣(self):\n        assert True\n");
        const QString before = head + limit + discount;
        const QString after = head + discount;
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(delta.lost.size(), 1);
        QCOMPARE(delta.lost.front().name, QStringLiteral("Test結帳::test_免運"));
        QCOMPARE(delta.lost.front().line, 1);
        QVERIFY(delta.gained.isEmpty());

        const QString other = QStringLiteral("tests/test_receipt.py");
        const QString receipt = QStringLiteral("def test_收據():\n    assert True\n");
        const auto added = je::testChanges(other, other, {}, receipt, changesOf({}, receipt));
        QCOMPARE(added.gained, QStringList{QStringLiteral("test_收據")});
        const auto hints = je::lostTestHints({delta, added}).first();
        QCOMPARE(hints.size(), 1);
        QVERIFY(hints.front().text.contains(QStringLiteral("Test結帳::test_免運")));
        const QString moved = QStringLiteral("def test_免運():\n    assert 50 >= 50\n");
        const auto relocated = je::testChanges(other, other, {}, moved, changesOf({}, moved));
        QVERIFY(je::lostTestHints({delta, relocated}).first().isEmpty());
    }

    void reviewUsesPythonIdentifierSpelling() {
        const QString path = QStringLiteral("test_names.py");
        const QString before = QStringLiteral("def test_cafe\u0301(): pass\nasync def test_𝔘(): pass\ndef test_a·b(): pass\n");
        const QString after = QStringLiteral("def test_café(): pass\nasync def test_U(): pass\ndef test_a·c(): pass\n");
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(delta.gained, QStringList{QStringLiteral("test_a·c")});
        QCOMPARE(delta.lost.size(), 1);
        QCOMPARE(delta.lost.front().name, QStringLiteral("test_a·b"));
    }

    void keepDigitsAndUnicodeInPythonIdentifiers() {
        const QString path = QStringLiteral("test_prices.py");
        const QString text = QStringLiteral("class\tTestV2:\n"
                                            "    def test1(self): pass\n"
                                            "    async  def\ttest2_Ａ(self): pass\n"
                                            "    def ｔest3(self): pass\n"
                                            "    def _test4(self): pass\n"
                                            "def test5_0(): pass\n");
        const auto delta = je::testChanges(path, path, {}, text, changesOf({}, text));
        const QStringList expected{QStringLiteral("TestV2::test1"), QStringLiteral("TestV2::test2_A"),
                                   QStringLiteral("TestV2::test3"), QStringLiteral("test5_0")};
        QCOMPARE(delta.gained, expected);
    }

    void continuedTestDeclarations_data() {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::newRow("def") << QStringLiteral("def test_fee(): pass\n") << QStringLiteral("def \\\n    test_fee(): pass\n");
        QTest::newRow("async and def") << QStringLiteral("async def test_fee(): pass\n")
                                       << QStringLiteral("async\\\ndef\\\ntest_fee(): pass\n");
        QTest::newRow("class") << QStringLiteral("class TestNorth:\n    def test_fee(self): pass\n")
                               << QStringLiteral("class \\\r\n    TestNorth:\r\n    def test_fee(self): pass\r\n");
        QTest::newRow("helper") << QStringLiteral("def helper():\n    def test_local(): pass\n")
                                << QStringLiteral("def \\\n    helper():\n    def test_local(): pass\n");
    }

    void continuedTestDeclarations() {
        QFETCH(QString, before);
        QFETCH(QString, after);
        const QString path = QStringLiteral("test_shop.py");
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        QVERIFY(delta.lost.isEmpty());
        QVERIFY(delta.gained.isEmpty());
    }

    void continuedMethodsKeepTheirOriginalLineAndScope() {
        const QString path = QStringLiteral("test_shop.py");
        const QString header = QStringLiteral("class TestShop:\n    def helper(self):\n        pass\n");
        const QString method = QStringLiteral("async \\\n        def \\\n        test_fee(self): pass\n");
        const QString tail = QStringLiteral("    def test_receipt(self): pass\n");
        const auto before = header + QStringLiteral("    ") + method + tail;
        const auto after = header + QStringLiteral("        ") + method;
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(delta.lost.size(), 2);
        QCOMPARE(delta.lost.first().name, QStringLiteral("TestShop::test_fee"));
        QCOMPARE(delta.lost.first().line, 3);
        QVERIFY(delta.lost.first().insideFunction);
        QCOMPARE(delta.lost.last().name, QStringLiteral("TestShop::test_receipt"));
        QVERIFY(!delta.lost.last().insideFunction);
    }

    void indentingATestIntoAnotherTestRemovesIt() {
        const QString path = QStringLiteral("test_shipping.py");
        const QString first = QStringLiteral("def test_小額():\n    assert shipping(49) == 5\n\n\n");
        const QString last = QStringLiteral("\n\ndef test_大額():\n    assert shipping(60) == 0\n");
        const auto before = first + QStringLiteral("def test_免運():\n    assert shipping(50) == 0\n") + last;
        const auto after = first + QStringLiteral("    def test_免運():\n        assert shipping(50) == 0\n") + last;
        const auto removed = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(removed.lost.size(), 1);
        QCOMPARE(removed.lost.front().name, QStringLiteral("test_免運"));
        QCOMPARE(removed.lost.front().line, 4);
        QVERIFY(removed.gained.isEmpty());
        const auto restored = je::testChanges(path, path, after, before, changesOf(after, before));
        QCOMPARE(restored.gained, QStringList{QStringLiteral("test_免運")});
        QVERIFY(restored.lost.isEmpty());
    }

    void explainOnlyConfirmedNestedTests_data() {
        QTest::addColumn<QString>("after");
        QTest::addColumn<bool>("nested");
        QTest::newRow("inside") << QStringLiteral("    def test_limit(): pass\n") << true;
        QTest::newRow("deleted") << QString() << false;
        QTest::newRow("renamed") << QStringLiteral("def check_limit(): pass\n") << false;
        QTest::newRow("another-name") << QStringLiteral("    def test_receipt(): pass\n") << false;
        QTest::newRow("another-line") << QStringLiteral("    x = 1\n    def test_limit(): pass\n") << false;
        QTest::newRow("quoted") << QStringLiteral("    '''def test_limit(): pass'''\n") << false;
    }

    void explainOnlyConfirmedNestedTests() {
        QFETCH(QString, after);
        QFETCH(bool, nested);
        const QString path = QStringLiteral("test_orders.py");
        const QString head = QStringLiteral("def helper():\n    pass\n");
        const auto before = head + QStringLiteral("def test_limit(): pass\n");
        const auto delta = je::testChanges(path, path, before, head + after, changesOf(before, head + after));
        QCOMPARE(delta.lost.size(), 1);
        const auto hints = je::lostTestHints({delta}).first();
        QCOMPARE(hints.size(), 1);
        QCOMPARE(hints.first().kind, Kind::RemovedTest);
        QCOMPARE(hints.first().line, 2);
        QCOMPARE(hints.first().text, nested ? QStringLiteral("Test test_limit is inside another function. Check its indentation.")
                                           : QStringLiteral("The test test_limit was removed or renamed."));
        je::TestChanges destination;
        destination.gained.append(QStringLiteral("test_limit"));
        const auto moved = je::lostTestHints({delta, delta, destination});
        QVERIFY(moved.first().isEmpty());
        QCOMPARE(moved.at(1), hints);
    }

    void showTheQualifiedNameOfANestedMethod() {
        const QString path = QStringLiteral("test_orders.py");
        const QString head = QStringLiteral("class TestOrder:\n    def helper(self):\n        pass\n");
        const auto before = head + QStringLiteral("    def test_U(self): pass\n");
        const auto after = head + QStringLiteral("        def test_𝔘(self): pass\n");
        const auto delta = je::testChanges(path, path, before, after, changesOf(before, after));
        const auto hints = je::lostTestHints({delta}).first();
        QCOMPARE(hints.size(), 1);
        QCOMPARE(hints.front().text, QStringLiteral("Test TestOrder::test_U is inside another function. Check its indentation."));
    }

    void aMoveKeepsTheMoreSpecificIndentationHint_data() {
        QTest::addColumn<bool>("separate");
        QTest::addColumn<bool>("extraFile");
        QTest::newRow("class renamed") << false << false;
        QTest::newRow("class renamed alongside other additions") << false << true;
        QTest::newRow("same class in two files") << true << false;
        QTest::newRow("moved to another class and file") << true << true;
    }

    void aMoveKeepsTheMoreSpecificIndentationHint() {
        QFETCH(bool, separate);
        QFETCH(bool, extraFile);
        const QString path = QStringLiteral("test_orders.py");
        const auto changes = [&](const QString& before, const QString& after) {
            return je::testChanges(path, path, before, after, changesOf(before, after));
        };
        const QString north = QStringLiteral("class TestNorth:\n    def helper(self): pass\n    def test_fee(self): pass\n");
        const QString nested = QStringLiteral("class TestNorth:\n    def helper(self):\n        def test_fee(self): pass\n");
        const QString south = QStringLiteral("class TestSouth:\n    def test_fee(self): pass\n");
        const QString west = QStringLiteral("class TestWest:\n    def test_fee(self): pass\n");
        QList<je::TestChanges> files;
        if (separate) {
            files = {changes(north, nested), changes(north, {}), changes({}, extraFile ? west : north)};
        } else {
            files = {changes(north + south, nested + west)};
            if (extraFile) {
                files.append(changes({}, QStringLiteral("def test_receipt(): pass\n")));
            }
        }
        const auto hints = je::lostTestHints(files);
        QCOMPARE(hints.size(), files.size());
        QCOMPARE(hints.first().size(), 1);
        QCOMPARE(hints.first().first().line, 2);
        QCOMPARE(hints.first().first().text, QStringLiteral("Test TestNorth::test_fee is inside another function. Check its indentation."));
        for (qsizetype i = 1; i < hints.size(); ++i) {
            QVERIFY(hints.at(i).isEmpty());
        }
    }

    void localDefinitionsDoNotCountAsMovedTests_data() {
        QTest::addColumn<QString>("body");
        QTest::newRow("helper") << QStringLiteral("def helper():\n    def test_fee(): pass\n");
        QTest::newRow("async") << QStringLiteral("async def helper():\n    async def test_fee(): pass\n");
        QTest::newRow("method") << QStringLiteral("class TestOrder:\n    def cost(self):\n        def test_fee(): pass\n");
        QTest::newRow("factory") << QStringLiteral("def build():\n    class TestOrder:\n        def test_fee(self): pass\n");
        QTest::newRow("comment") << QStringLiteral("def helper():\n# a comment\n    def test_fee(): pass\n");
        QTest::newRow("docstring") << QStringLiteral("def helper():\n    '''\nexample\n'''\n    def test_fee(): pass\n");
        QTest::newRow("signature") << QStringLiteral("def helper(\n    item,\n):\n    def test_fee(): pass\n");
        QTest::newRow("expression") << QStringLiteral("def helper():\n    x = (\n1+2\n)\n    def test_fee(): pass\n");
        QTest::newRow("continued") << QStringLiteral("def helper():\n    x = 1 + \\\n2\n    def test_fee(): pass\n");
        QTest::newRow("tab") << QStringLiteral("def helper():\n\tdef test_fee(): pass\n");
    }

    void localDefinitionsDoNotCountAsMovedTests() {
        QFETCH(QString, body);
        const QString path = QStringLiteral("test_orders.py");
        const auto after = body + QStringLiteral("def test_other(): pass\n");
        auto added = je::testChanges(path, path, {}, after, changesOf({}, after));
        QCOMPARE(added.gained, QStringList{QStringLiteral("test_other")});
        je::TestChanges source;
        source.lost.append({QStringLiteral("test_fee"), 2});
        const auto hints = je::lostTestHints({source, added}).first();
        QCOMPARE(hints.size(), 1);
        QCOMPARE(hints.first().kind, Kind::RemovedTest);
        QCOMPARE(hints.first().line, 2);
        const auto removed = je::testChanges(path, path, after, {}, changesOf(after, {}));
        QCOMPARE(removed.lost.size(), 1);
        QCOMPARE(removed.lost.first().name, QStringLiteral("test_other"));
    }

    void conditionalsCanStillDefineTestsAfterAFunction() {
        const QString path = QStringLiteral("test_orders.py");
        const QString before = QStringLiteral(
            "class TestOrders:\n"
            "    def helper(self): pass\n"
            "    if True:\n"
            "        def test_method(self): pass\n"
            "if True:\n"
            "    def test_module(): pass\n");
        const auto removed = je::testChanges(path, path, before, {}, changesOf(before, {}));
        QCOMPARE(removed.lost.size(), 2);
        QCOMPARE(removed.lost.first().name, QStringLiteral("TestOrders::test_method"));
        QCOMPARE(removed.lost.last().name, QStringLiteral("test_module"));
    }

    void stringsCannotSupplyTests() {
        const QString path = QStringLiteral("tests/test_shipping.py");
        const QString samples = QStringLiteral("samples = r'''\nclass TestExample:\n    async def test_limit(self):\n        pass\n'''\n");
        const QString control = QStringLiteral("def test_control():\n    pass\n");
        const auto removed = je::testChanges(path, path, samples + control, control, changesOf(samples + control, control));
        QVERIFY(removed.lost.isEmpty());
        const auto added = je::testChanges(path, path, control, samples + control, changesOf(control, samples + control));
        QVERIFY(added.gained.isEmpty());
    }

    void aQuotedClassCannotOwnARealTest() {
        const QString path = QStringLiteral("test_checkout.py");
        const QString after = QStringLiteral("class TestCheckout:\n    \"\"\"\nclass TestExample:\n    \"\"\"\n");
        const QString before = after + QStringLiteral("    def test_limit(self):\n        pass\n");
        const auto removed = je::testChanges(path, path, before, after, changesOf(before, after));
        QCOMPARE(removed.lost.size(), 1);
        QCOMPARE(removed.lost.front().name, QStringLiteral("TestCheckout::test_limit"));
        QCOMPARE(removed.lost.front().line, 4);
    }

    void reviewFindsATestWrappedInQuotes() {
        TestRepo repo;
        repo.init();
        const QByteArray tests = "\n\ndef test_below_limit():\n    assert 49 < 50\n\n\n";
        const QByteArray limit = "def test_limit():\n    assert 50 >= 50\n";
        repo.write("test_limit.py", "version = 1\n" + tests + limit);
        repo.git({"add", "."});
        repo.git({"commit", "-m", "shipping"});
        const je::CheckpointStore store = je::openCheckpointStore(repo.context(), store_.path(), nullptr);
        QVERIFY(store.isValid());
        repo.write("test_limit.py", "version = 2\n" + tests + "\"\"\"\n" + limit + "\"\"\"\n");
        repo.write("test_docs.py", "sample = '''\ndef test_limit():\n    pass\n'''\n");
        const je::Review review = je::readReview(store, {});
        QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
        QCOMPARE(review.files.size(), 2);
        QHash<QString, QList<je::ReviewHint>> hints;
        for (const je::ReviewFile& file : review.files) {
            hints.insert(file.change.path, file.hints);
        }
        QVERIFY(hints.value("test_docs.py").isEmpty());
        const auto found = hints.value("test_limit.py");
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.front().kind, Kind::RemovedTest);
        QVERIFY(found.front().text.contains(QStringLiteral("test_limit")));
        QCOMPARE(found.front().line, 8);
    }

    void onlyProblemsInNewCode() {
        const QString before = QStringLiteral("a = 1\nold(x)\nb = 2\n");
        const QString after = QStringLiteral("a = 1\nif a:\n    old(x)\n    new(y)\nb = 2\n");
        const QList<je::DiffHunk> changes = changesOf(before, after);
        const QList<je::ReviewHint> hints = je::problemHints({problem(0, "outside"), problem(2, "moved"), problem(3, "Name `y`\n\nhelp: more"), problem(3, "style", je::DiagnosticSeverity::Hint)}, before, after, changes);
        QCOMPARE(hints.size(), 1);
        QCOMPARE(hints.first().line, 3);
        QVERIFY(hints.first().text.endsWith(QStringLiteral("Name `y`")));
    }

    void changedLinesThatDidNotRun() {
        using Mark = je::CoverageMark;
        const QList<Mark> marks{Mark::Missing, Mark::Covered, Mark::Missing, Mark::None, Mark::Missing, Mark::Covered, Mark::Missing, Mark::Missing};
        const QList<je::ReviewHint> hints = je::coverageHints(marks, {{1, 0, 1, 5}});
        QCOMPARE(hints.size(), 1);
        QCOMPARE(hints.first().line, 2);
        QVERIFY(hints.first().text.contains(QStringLiteral("3")) && hints.first().text.contains(QStringLiteral("5")));
        QCOMPARE(je::coverageHints(marks, {{0, 0, 0, 1}, {5, 1, 5, 1}, {6, 0, 6, 1}}).size(), 2);
        QCOMPARE(je::coverageHints({}, {{0, 0, 0, 3}}).size(), 0);
    }

    void classRenamesPreferTheSameFileAfterExactMoves() {
        const QString path = QStringLiteral("test_stores.py");
        const QString north = QStringLiteral("class TestNorth:\n    def test_fee(self): pass\n");
        const QString south = QStringLiteral("class TestSouth:\n    def test_fee(self): pass\n");
        const QString west = QStringLiteral("class TestWest:\n    def test_fee(self): pass\n");
        const auto first = je::testChanges(path, path, north, {}, changesOf(north, {}));
        const auto renamed = je::testChanges(path, path, south, west, changesOf(south, west));
        const auto local = je::lostTestHints({first, renamed});
        QCOMPARE(local.at(0).size(), 1);
        QVERIFY(local.at(0).first().text.contains(QStringLiteral("TestNorth::test_fee")));
        QVERIFY(local.at(1).isEmpty());

        const auto moved = je::testChanges(path, path, south, north, changesOf(south, north));
        const auto exact = je::lostTestHints({first, moved});
        QVERIFY(exact.at(0).isEmpty());
        QCOMPARE(exact.at(1).size(), 1);
        QVERIFY(exact.at(1).first().text.contains(QStringLiteral("TestSouth::test_fee")));

        const auto added = je::testChanges(path, path, {}, west, changesOf({}, west));
        const auto removed = je::testChanges(path, path, west, {}, changesOf(west, {}));
        const auto simultaneous = je::lostTestHints({first, added, removed, renamed});
        QCOMPARE(simultaneous.at(0), local.at(0));
        QVERIFY(simultaneous.at(1).isEmpty());
        QVERIFY(simultaneous.at(2).isEmpty());
        QVERIFY(simultaneous.at(3).isEmpty());
    }

    void classDeclarationOrderDoesNotChangeTheSourceOfADeletion() {
        const QString path = QStringLiteral("test_prices.py");
        const auto method = [](const QString& region) {
            return QStringLiteral("class Test%1:\n    def test_fee(self): pass\n").arg(region);
        };
        const auto changes = [&](const QString& before, const QString& after) {
            return je::testChanges(path, path, before, after, changesOf(before, after));
        };
        const auto removed = changes(method("Lost"), {});
        const auto moved = method("Moved");
        const auto renamed = method("BlueNew");
        const auto green = changes(method("Green"), moved);
        const auto source = changes(moved, {});
        for (const auto& order : {moved + renamed, renamed + moved}) {
            const auto blue = changes(method("Blue"), order);
            const auto hints = je::lostTestHints({removed, blue, green, source});
            QCOMPARE(hints.first().size(), 1);
            QVERIFY(hints.first().first().text.contains(QStringLiteral("TestLost::test_fee")));
            QVERIFY(hints.at(1).isEmpty());
            QVERIFY(hints.at(2).isEmpty());
            QVERIFY(hints.at(3).isEmpty());
        }
    }

    void aMoveBeyondTheHintLimitStillCountsOnlyOnce() {
        constexpr int kHintLimit = 50;
        je::TestChanges many;
        for (int line = 0; line < kHintLimit; ++line) {
            many.lost.append({QStringLiteral("test_%1").arg(line), line});
        }
        many.lost.append({QStringLiteral("TestFirst::test_fee"), kHintLimit});
        je::TestChanges other;
        other.lost.append({QStringLiteral("TestSecond::test_fee"), 7});
        je::TestChanges destination;
        destination.gained.append(QStringLiteral("TestNew::test_fee"));
        const auto hints = je::lostTestHints({many, other, destination});
        QCOMPARE(hints.size(), 3);
        QCOMPARE(hints.at(0).size(), kHintLimit);
        QCOMPARE(hints.at(0).last().line, kHintLimit - 1);
        QCOMPARE(hints.at(1).size(), 1);
        QCOMPARE(hints.at(1).first().line, 7);
        QVERIFY(hints.at(2).isEmpty());
    }

    void movedMethodsKeepTheirClassAcrossFiles_data() {
        QTest::addColumn<bool>("separate");
        QTest::newRow("two classes from one file") << false;
        QTest::newRow("two classes from different files") << true;
    }

    void movedMethodsKeepTheirClassAcrossFiles() {
        QFETCH(bool, separate);
        TestRepo repo;
        repo.init();
        const QByteArray first = "class TestLost:\n    def test_fee(self): pass\n";
        const QByteArray second = "class TestMoved:\n    def test_fee(self): pass\n";
        repo.write("test_a.py", separate ? first : first + second);
        if (separate) {
            repo.write("test_b.py", second);
        }
        repo.git({"add", "."});
        repo.git({"commit", "-m", "stores"});
        const auto store = je::openCheckpointStore(repo.context(), store_.path(), nullptr);
        QVERIFY(store.isValid());
        repo.write("test_a.py", "pass\n");
        if (separate) {
            repo.write("test_b.py", "pass\n");
        }
        repo.write("test_c.py", second);
        const auto review = je::readReview(store, {});
        QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
        QCOMPARE(review.files.size(), separate ? 3 : 2);
        for (const auto& file : review.files) {
            if (file.change.path == u"test_a.py") {
                QCOMPARE(file.hints.size(), 1);
                QCOMPARE(file.hints.first().kind, Kind::RemovedTest);
                QCOMPARE(file.hints.first().text, QStringLiteral("The test TestLost::test_fee was removed or renamed."));
            } else {
                QVERIFY(file.hints.isEmpty());
            }
        }
    }

    /// 測試搬到另一個檔案不算不見，刪掉整個檔案才算 / A test moved to another file is not gone; a deleted file loses its tests.
    void aWholeReviewKnowsMovedTestsFromRemovedOnes() {
        TestRepo repo;
        repo.init();
        QVERIFY(QDir(repo.dir.path()).mkdir("tests"));
        repo.write("tests/test_a.py", "def test_moved():\n    assert 1\n\n\ndef test_stays():\n    assert 2\n");
        repo.write("tests/test_b.py", "def test_deleted():\n    assert 3\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "tests"});
        const je::CheckpointStore store = je::openCheckpointStore(repo.context(), store_.path(), nullptr);
        QVERIFY(store.isValid());
        repo.write("tests/test_a.py", "def test_stays():\n    assert 2\n");
        repo.write("tests/test_c.py", "def test_moved():\n    assert 1\n\n\ndef test_extra():\n    assert 4\n");
        QVERIFY(QFile::remove(repo.dir.filePath("tests/test_b.py")));
        const je::Review review = je::readReview(store, {});
        QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
        QHash<QString, QList<je::ReviewHint>> hints;
        for (const je::ReviewFile& file : review.files) {
            hints.insert(file.change.path, file.hints);
        }
        QCOMPARE(hints.size(), 3);
        QCOMPARE(hints.value("tests/test_a.py").size(), 0);
        QCOMPARE(hints.value("tests/test_c.py").size(), 0);
        QCOMPARE(hints.value("tests/test_b.py").size(), 1);
        QVERIFY(hints.value("tests/test_b.py").first().text.contains(QStringLiteral("test_deleted")));
    }
};

QTEST_GUILESS_MAIN(TestReviewHints)
#include "test_review_hints.moc"
