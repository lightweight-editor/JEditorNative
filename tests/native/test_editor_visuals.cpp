#include "core/EditorGuides.h"
#include "core/EditorViewOptions.h"
#include "core/ExternalDocs.h"
#include "core/InlayHints.h"
#include "syntax/PythonScopes.h"
#include "syntax/SyntaxTree.h"

#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

#include <tree_sitter/api.h>

namespace {

// 用內建的 Python 文法解析一段文字（UTF-16，和編輯器一樣）/ Parse text with the built-in Python grammar, as UTF-16.
struct Parsed {
    explicit Parsed(const QString& source) : text(source), parser(ts_parser_new()) {
        ts_parser_set_language(parser, je::grammarFor("python"));
        tree = ts_parser_parse_string_encoding(parser, nullptr, reinterpret_cast<const char*>(text.utf16()),
                                               static_cast<uint32_t>(text.size() * 2), TSInputEncodingUTF16LE);
    }
    ~Parsed() {
        ts_tree_delete(tree);
        ts_parser_delete(parser);
    }
    Parsed(const Parsed&) = delete;
    Parsed& operator=(const Parsed&) = delete;
    QString text;
    TSParser* parser;
    TSTree* tree = nullptr;
};

const char kModule[] = "import os\n"                // 0
                       "\n"                         // 1
                       "class Outer:\n"             // 2
                       "    @property\n"            // 3
                       "    def value(self):\n"     // 4
                       "        if True:\n"         // 5
                       "            return 1\n"     // 6
                       "\n"                         // 7
                       "    def other(self):\n"     // 8
                       "        pass\n"             // 9
                       "\n"                         // 10
                       "def helper():\n"            // 11
                       "    return 2\n"             // 12
                       "\n"                         // 13
                       "if __name__ == '__main__':\n"  // 14
                       "    helper()\n";            // 15

}  // namespace

class TestEditorVisuals : public QObject {
    Q_OBJECT

private slots:
    void indentGuidesContinueThroughBlankLines() {
        const QStringList lines = {"def f():", "    a = 1", "", "    if a:", "        b()", "", "x = 2"};
        QCOMPARE(je::indentGuideDepths(lines, 4), (QList<int>{0, 1, 1, 1, 2, 0, 0}));
        QCOMPARE(je::indentColumns("\t  x", 4), 6);
    }

    void indentScopesWalkUpToShallowerLines() {
        const QStringList lines = {"function f() {", "  if (x) {", "    y();", "", "  }", "}"};
        QCOMPARE(je::indentScopeLines(lines, 2, 4), (QList<int>{0, 1}));
        QCOMPARE(je::indentScopeLines(lines, 3, 4), (QList<int>{0, 1}));
        QCOMPARE(je::indentScopeLines(lines, 0, 4), QList<int>{});
        QCOMPARE(je::parseGuideColumns("100, 80, x, 80"), (QList<int>{80, 100}));
    }

    void pythonScopeChainsFollowDefinitions() {
        const Parsed parsed(QString::fromLatin1(kModule));
        const QList<je::ScopeHeader> chain = je::pythonScopeChain(parsed.tree, parsed.text, 6);
        QCOMPARE(chain.size(), 2);
        QCOMPARE(chain[0].name, QString("Outer"));
        QVERIFY(chain[0].isClass);
        QCOMPARE(chain[1].name, QString("value"));
        QCOMPARE(chain[1].line, 4);
        QVERIFY(je::pythonScopeChain(parsed.tree, parsed.text, 0).isEmpty());
        QCOMPARE(je::pythonScopeChain(parsed.tree, parsed.text, 12).constFirst().name, QString("helper"));
        QCOMPARE(je::pythonDefinitionLines(parsed.tree), (QList<int>{2, 3, 8, 11}));
    }

    void runMarkersFindMainAndTests() {
        const Parsed module(QString::fromLatin1(kModule));
        const QList<je::RunMarker> main = je::pythonRunMarkers(module.tree, module.text, false);
        QCOMPARE(main.size(), 1);
        QCOMPARE(main[0].line, 14);
        QCOMPARE(main[0].kind, je::RunMarker::Kind::Main);

        const Parsed tests(QStringLiteral("import unittest\n\ndef test_one():\n    pass\n\nclass TestApp:\n    def test_two(self):\n"
                                          "        pass\n    def helper(self):\n        pass\n\nclass Case(unittest.TestCase):\n"
                                          "    def test_three(self):\n        pass\n"));
        const QList<je::RunMarker> markers = je::pythonRunMarkers(tests.tree, tests.text, true);
        QCOMPARE(markers.size(), 5);
        QCOMPARE(markers[0].nodePath, QString("test_one"));
        QCOMPARE(markers[1].kind, je::RunMarker::Kind::TestClass);
        QCOMPARE(markers[2].nodePath, QString("TestApp::test_two"));
        QCOMPARE(markers[4].nodePath, QString("Case::test_three"));
        // 不是測試檔時，只有繼承 TestCase 的類別算 / Outside a test file only TestCase subclasses count.
        QCOMPARE(je::pythonRunMarkers(tests.tree, tests.text, false).size(), 2);
    }

    void inlayHintsParseAndJoinPerLine() {
        const QByteArray json = R"([{"position":{"line":0,"character":9},"label":": int","kind":1},
            {"position":{"line":0,"character":4},"label":[{"value":"x"},{"value":"="}],"kind":2},
            {"position":{"line":1,"character":0},"label":"","kind":1}])";
        const QList<je::InlayHint> hints = je::parseInlayHints(QJsonDocument::fromJson(json).array());
        QCOMPARE(hints.size(), 2);
        QCOMPARE(hints[1].label, QString("x="));
        QCOMPARE(hints[1].kind, je::InlayHint::Kind::Parameter);
        QCOMPARE(je::inlayLineText(hints, true, true), QString("x=  : int"));
        QCOMPARE(je::inlayLineText(hints, true, false), QString(": int"));
    }

    void externalDocumentationPointsAtDocsOrPyPI() {
        QCOMPARE(je::externalDocumentationUrl("C:/x/typeshed-fallback/stdlib/json/__init__.pyi", "dumps").toString(),
                 QString("https://docs.python.org/3/library/json.html#json.dumps"));
        QCOMPARE(je::externalDocumentationUrl("C:/x/typeshed-fallback/stdlib/os/path.pyi", "join").toString(),
                 QString("https://docs.python.org/3/library/os.html#os.path.join"));
        QCOMPARE(je::externalDocumentationUrl("C:/x/stdlib/builtins.pyi", "len").toString(),
                 QString("https://docs.python.org/3/library/functions.html#len"));
        QCOMPARE(je::externalDocumentationUrl("C:/p/.venv/Lib/site-packages/requests_toolbelt/x.py", "y").toString(),
                 QString("https://pypi.org/project/requests-toolbelt/"));
        QVERIFY(je::externalDocumentationUrl("C:/p/app/main.py", "run").isEmpty());
        QVERIFY(je::pythonDocsSearchUrl("asyncio").toString().contains("q=asyncio"));
    }

    void viewOptionsRoundTripThroughSettings() {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("o.ini"), QSettings::IniFormat);
        QCOMPARE(je::loadEditorViewOptions(settings), je::EditorViewOptions());
        je::EditorViewOptions options;
        options.rightMargin = 88;
        options.visualGuides = {72, 100};
        options.stickyLines = false;
        options.inlayParameters = true;
        je::saveEditorViewOptions(settings, options);
        QCOMPARE(je::loadEditorViewOptions(settings), options);
    }
};

QTEST_GUILESS_MAIN(TestEditorVisuals)
#include "test_editor_visuals.moc"
