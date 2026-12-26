#include "core/CodeInspection.h"
#include "core/RopeBridge.h"
#include "syntax/PythonClassInfo.h"

#include <QJsonArray>
#include <QtTest>

class TestRefactor : public QObject {
    Q_OBJECT

private slots:
    void offsetsCountCodePointsNotUtf16Units() {
        const QString text = QString::fromUtf8("a😀b名c");
        QCOMPARE(je::codePointOffset(text, 3), 2);
        QCOMPARE(je::codePointOffset(text, 5), 4);
        QCOMPARE(je::utf16Position(text, 2), 3);
        QCOMPARE(je::utf16Position(text, 4), 5);
        QCOMPARE(je::utf16Position(text, 99), static_cast<int>(text.size()));
    }

    void theMinimalEditTouchesOnlyTheDifference() {
        const je::LspTextEdit edit = je::minimalEdit("x = 1\ny = x * 2\n", "x = 1\nproduct = x * 2\ny = product\n");
        QCOMPARE(edit.range.start, (je::LspPosition{1, 0}));
        QCOMPARE(edit.newText, QString("product = x * 2\ny = product"));
        QCOMPARE(edit.range.end, (je::LspPosition{1, 9}));
        const je::LspTextEdit prepend = je::minimalEdit("b\n", "a\nb\n");
        QCOMPARE(prepend.range.start, (je::LspPosition{0, 0}));
        QCOMPARE(prepend.newText, QString("a\n"));
        QCOMPARE(je::applyTextEdits("x = 1\ny = x * 2\n", {edit}), QString("x = 1\nproduct = x * 2\ny = product\n"));
    }

    void minimalEditsNeverCutInsideSurrogatePairs() {
        const auto edit = je::minimalEdit(QString::fromUtf8("x😀y"), QString::fromUtf8("x😄y"));
        QCOMPARE(edit.range.start.character, 1);
        QCOMPARE(edit.range.end.character, 3);
        QCOMPARE(edit.newText, QString::fromUtf8("😄"));
    }

    void resultsKeepTheirOrderAndLineBreaksAreNormalised() {
        const QByteArray json = R"j(warning: noise
{"description": "Renaming", "operations": [
 {"op": "write", "path": "C:/p/main.py", "text": "a\r\nb\r\n"},
 {"op": "move", "path": "C:/p/geo.py", "target": "C:/p/shapes.py"},
 {"op": "remove", "path": "C:/p/old.py"}]})j";
        const je::RefactorResult result = je::parseRefactorResult(json);
        QVERIFY(result.error.isEmpty());
        QCOMPARE(result.operations.size(), 3);
        QCOMPARE(result.operations[0].text, QString("a\nb\n"));
        QCOMPARE(result.operations[1].kind, je::RefactorOperation::Kind::Move);
        QCOMPARE(result.operations[1].target, QString("C:/p/shapes.py"));
        QCOMPARE(result.operations[2].kind, je::RefactorOperation::Kind::Remove);
        const je::RefactorResult missing = je::parseRefactorResult(R"j({"error": "No module named 'rope'", "missing": "rope"})j");
        QCOMPARE(missing.missingModule, QString("rope"));
        QVERIFY(!je::parseRefactorResult("Traceback ...").error.isEmpty());
    }

    void signatureEditsBecomeRopeSteps() {
        // (a, b, c) → (c, x=1, a)：刪 b、在最後加 x、再重排 / Remove b, add x last, then reorder.
        const QList<je::SignatureParameter> final = {{2, "c", "", ""}, {-1, "x", "1", "5"}, {0, "a", "", ""}};
        const QJsonArray changers = je::signatureChangers(3, final);
        QCOMPARE(changers.size(), 3);
        QCOMPARE(changers[0].toObject().value("type").toString(), QString("remove"));
        QCOMPARE(changers[0].toObject().value("index").toInt(), 1);
        QCOMPARE(changers[1].toObject().value("index").toInt(), 2);
        QCOMPARE(changers[1].toObject().value("value").toString(), QString("5"));
        // 目前是 (a, c, x)；新位置依序放 c、x、a，也就是目前的第 1、2、0 個
        // Now (a, c, x); the new positions take c, x and a, which are current 1, 2 and 0.
        QCOMPARE(changers[2].toObject().value("order").toArray(), (QJsonArray{1, 2, 0}));
        QVERIFY(je::signatureChangers(2, {{0, "a", "", ""}, {1, "b", "", ""}}).isEmpty());
    }

    void ruffAndPyrightResultsMergeByFile() {
        // Windows 的路徑不分大小寫、pyright 給反斜線，兩邊仍要併成同一個檔；Linux 上兩邊都給同一個 / 路徑
        // On Windows paths ignore case and pyright prints backslashes, yet both still merge into one file; on Linux
        // both tools print the same /-separated path.
#ifdef Q_OS_WIN
        const QString drive = QStringLiteral("C:");
        const QByteArray pyrightFile = "c:\\\\p\\\\a.py";
#else
        const QString drive;
        const QByteArray pyrightFile = "/p/a.py";
#endif
        // moc 讀不懂多行的原始字串，所以用一般字串 / moc cannot read multi-line raw strings, so plain ones.
        const QByteArray ruff =
            "[{\"code\": \"F401\", \"message\": \"`os` imported but unused\", \"filename\": \"" + drive.toUtf8() + "/p/a.py\","
            " \"location\": {\"row\": 1, \"column\": 8}, \"end_location\": {\"row\": 1, \"column\": 10}},"
            " {\"code\": null, \"message\": \"SyntaxError\", \"filename\": \"" + drive.toUtf8() + "/p/b.py\","
            " \"location\": {\"row\": 3, \"column\": 1}, \"end_location\": {\"row\": 3, \"column\": 2}}]";
        const QByteArray pyright =
            "{\"generalDiagnostics\": [{\"file\": \"" + pyrightFile + "\", \"severity\": \"error\","
            " \"message\": \"x is not defined\", \"rule\": \"reportUndefinedVariable\","
            " \"range\": {\"start\": {\"line\": 4, \"character\": 0}, \"end\": {\"line\": 4, \"character\": 1}}}]}";
        je::ProblemsByFile all = je::parseRuffJson(ruff);
        QCOMPARE(all.value(drive + "/p/a.py").first().range.start, (je::LspPosition{0, 7}));
        QCOMPARE(all.value(drive + "/p/b.py").first().severity, je::DiagnosticSeverity::Error);
        je::mergeProblems(all, je::parsePyrightJson(pyright));
        QCOMPARE(all.size(), 2);
        QCOMPARE(all.value(drive + "/p/a.py").size(), 2);
        QCOMPARE(all.value(drive + "/p/a.py").last().code, QString("reportUndefinedVariable"));
        QCOMPARE(je::withoutExcluded(all, drive + "/p", {}).size(), 2);
        all.insert(drive + "/p/build/gen.py", {je::Diagnostic{}});
        QCOMPARE(je::withoutExcluded(all, drive + "/p", {"build"}).size(), 2);
    }

    void classesAndTheirMethodsAreRead() {
        const QString source = "import abc\n\nclass Base(abc.ABC, metaclass=abc.ABCMeta):\n"
                               "    @abc.abstractmethod\n    def run(self, path: str, *args, mode='r', **options) -> int:\n        ...\n\n"
                               "    @staticmethod\n    def make(x):\n        return x\n\n"
                               "    async def fetch(self, url, *, timeout=1):\n        pass\n\n"
                               "class Child(Base):\n    value = 1\n";
        const auto base = je::pythonClassNamed(source, "Base");
        QVERIFY(base.has_value());
        QCOMPARE(base->bases, QStringList{"abc.ABC"});
        QCOMPARE(base->methods.size(), 3);
        QVERIFY(base->methods[0].isAbstract);
        QCOMPARE(base->methods[0].callArguments, QString("path, *args, mode=mode, **options"));
        QCOMPARE(base->methods[2].callArguments, QString("url, timeout=timeout"));
        const auto child = je::pythonClassAt(source, 15);
        QCOMPARE(child->name, QString("Child"));
        QCOMPARE(child->bodyIndent, QString("    "));
        QCOMPARE(je::pythonMethodStub(base->methods[0], "    ", true, 4),
                 QString("    def run(self, path: str, *args, mode='r', **options) -> int:\n        pass\n"));
        QCOMPARE(je::pythonMethodStub(base->methods[2], "    ", false, 4),
                 QString("    async def fetch(self, url, *, timeout=1):\n        return await super().fetch(url, timeout=timeout)\n"));
        const auto span = je::pythonDefinitionAt(source, 4, 9);
        QVERIFY(span.has_value());
        QCOMPARE(span->name, QString("run"));
        QCOMPARE(span->firstLine, 3);
        QCOMPARE(span->lastLine, 5);
        QVERIFY(!je::pythonDefinitionAt(source, 0, 2).has_value());
        QCOMPARE(je::pythonDefinitionAt(source, 15, 4)->name, QString("value"));
        QCOMPARE(je::pythonMethodStub(base->methods[1], "    ", false, 4),
                 QString("    @staticmethod\n    def make(x):\n        pass\n"));
    }

    void safeDeleteRequiresAnIndependentAssignment() {
        QVERIFY(!je::pythonDefinitionAt("drop = 1; keep = 2\n", 0, 1));
        QVERIFY(!je::pythonDefinitionAt("keep = 1; drop = 2\n", 0, 11));
        QVERIFY(!je::pythonDefinitionAt("if ready: drop = 1\n", 0, 11));
        QVERIFY(!je::pythonDefinitionAt("drop = keep = 1\n", 0, 1));
        QVERIFY(!je::pythonDefinitionAt("keep = drop = 1\n", 0, 8));
        const auto span = je::pythonDefinitionAt("drop = (\n    1\n)  # note\nkeep = 2\n", 0, 1);
        QVERIFY(span);
        QCOMPARE(span->lastLine, 2);
    }

    void overridesRespectDescriptorsAndIgnoreParameterComments() {
        const auto base = je::pythonClassNamed("class Base:\n    @property\n    def size(self): return 3\n"
                                               "    def work(\n        # receiver\n        self, value): pass\n", "Base");
        QVERIFY(base);
        QCOMPARE(base->methods.size(), 2);
        QCOMPARE(je::pythonMethodStub(base->methods[0], "    ", false, 4),
                 QString("    @property\n    def size(self):\n        return super().size\n"));
        QCOMPARE(base->methods[1].callArguments, QString("value"));
    }
};

QTEST_GUILESS_MAIN(TestRefactor)
#include "test_refactor.moc"
