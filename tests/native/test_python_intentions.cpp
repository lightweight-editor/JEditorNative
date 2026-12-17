#include "syntax/PythonEditing.h"
#include "syntax/PythonIntentions.h"

#include <QtTest>

namespace {

// "|" 標出游標位置；回傳套用 id 那個意圖之後的文字，沒有這個意圖時回傳 "<none>"
// "|" marks the caret; returns the text after applying the intention id, or "<none>" when it is not offered.
QString applyIntention(QString source, const QString& id, const je::IntentionContext& context = {}) {
    const int caret = static_cast<int>(source.indexOf(u'|'));
    source.remove(caret, 1);
    const je::PythonTree tree = je::parsePython(source);
    for (const je::IntentionOffer& offer : je::pythonIntentions(tree.get(), source, caret, context)) {
        if (offer.id == id) {
            return offer.clipboard.isEmpty() ? je::applySourceEdits(source, offer.edits) : offer.clipboard;
        }
    }
    return QStringLiteral("<none>");
}

QStringList offeredIds(QString source) {
    const int caret = static_cast<int>(source.indexOf(u'|'));
    source.remove(caret, 1);
    const je::PythonTree tree = je::parsePython(source);
    QStringList ids;
    for (const je::IntentionOffer& offer : je::pythonIntentions(tree.get(), source, caret)) {
        ids.append(offer.id);
    }
    return ids;
}

}  // namespace

class TestPythonIntentions : public QObject {
    Q_OBJECT

private slots:
    void annotateOnlyMissingSignatureTypes() {
        const QString id = "PyAnnotateFunction";
        QCOMPARE(applyIntention("async def f|(x, /, y: int = 3, *args, z=None, **kw) -> str: pass\n", id),
                 QString("async def f(x: object, /, y: int = 3, *args: object, z: object = None, **kw: object) -> str: pass\n"));
        QCOMPARE(applyIntention("class A:\n    def __init__|(self, x): pass\n", id),
                 QString("class A:\n    def __init__(self, x: object) -> None: pass\n"));
        QCOMPARE(applyIntention("class A:\n    @classmethod\n    def make(\n        cls, *, na|me,  # note\n    ): pass\n", id),
                 QString("class A:\n    @classmethod\n    def make(\n        cls, *, name: object,  # note\n    ) -> object: pass\n"));
        QCOMPARE(applyIntention("def f|(): pass\n", id), QString("def f() -> object: pass\n"));
        QVERIFY(!offeredIds("def f|(x: int) -> str: pass\n").contains(id));
        QVERIFY(!offeredIds("def f|(x):  # type: (int) -> int\n    return x\n").contains(id));
        QVERIFY(!offeredIds("def f(x):\n    re|turn x\n").contains(id));
    }

    void signatureSelectsFirstInsertedType() {
        const QString text = QStringLiteral("def f(a: str, b=func(1, 2)): pass\n");
        const auto tree = je::parsePython(text);
        for (const auto& item : je::pythonIntentions(tree.get(), text, 4)) {
            if (item.id == u"PyAnnotateFunction") {
                const QString result = je::applySourceEdits(text, item.edits);
                QCOMPARE(result, QString("def f(a: str, b: object = func(1, 2)) -> object: pass\n"));
                QCOMPARE(result.mid(item.caret, item.selectionLength), QString("object"));
                QCOMPARE(item.caret, result.indexOf(u"object"));
                return;
            }
        }
        QFAIL("Signature intention missing");
    }

    void aliasOnlyChangesReferencesOfTheImportedName() {
        const QString text = "from os import getcwd\nprint(getcwd())\ndef f(getcwd): return getcwd\n";
        const je::PythonTree tree = je::parsePython(text);
        QVERIFY(!je::importBindingAt(tree.get(), text, 6));
        const auto binding = je::importBindingAt(tree.get(), text, 17);
        QVERIFY(binding);
        QCOMPARE(binding->name, QString("getcwd"));
        const QList<int> locations{15, 28, 28};
        const auto offer = je::addImportAlias(tree.get(), text, *binding, locations, "cwd");
        QVERIFY(offer);
        QCOMPARE(je::applySourceEdits(text, offer->edits),
                 QString("from os import getcwd as cwd\nprint(cwd())\ndef f(getcwd): return getcwd\n"));
        for (const auto& bad : {"f", "if", "a.b", "getcwd", "a b", "42"}) {
            QVERIFY(!je::addImportAlias(tree.get(), text, *binding, locations, bad));
        }
        QVERIFY(!je::addImportAlias(tree.get(), text, *binding, {}, "cwd"));
        for (const QString& invalid : QStringList{"import os.path", "import os as other", "import os.path as other"}) {
            const auto parsed = je::parsePython(invalid);
            QVERIFY(!je::importBindingAt(parsed.get(), invalid, 8));
        }
    }

    void comparisonsFlipAndNegate() {
        QCOMPARE(applyIntention("if a <| b:\n    pass\n", "PyFlipComparison"), QString("if b > a:\n    pass\n"));
        QCOMPARE(applyIntention("ok = x is| not None\n", "PyNegateComparison"), QString("ok = not x is None\n"));
        QCOMPARE(applyIntention("ok = not (x =|= 1)\n", "PyNegateComparison"), QString("ok = x != 1\n"));
        QCOMPARE(applyIntention("ok = a in| b\n", "PyFlipComparison"), QString("<none>"));
    }

    void deMorganWorksBothWays() {
        QCOMPARE(applyIntention("x = a a|nd not b and c\n", "PyDemorgan"), QString("x = not (not a or b or not c)\n"));
        QCOMPARE(applyIntention("x = not (a o|r b)\n", "PyDemorgan"), QString("x = not a and not b\n"));
    }

    void ifStatementsInvertSplitAndJoin() {
        QCOMPARE(applyIntention("def f(a):\n    i|f a > 1:\n        x()\n    else:\n        y()\n", "PyInvertIfCondition"),
                 QString("def f(a):\n    if not (a > 1):\n        y()\n    else:\n        x()\n"));
        QCOMPARE(applyIntention("i|f a and b:\n    go()\n", "PySplitIf"), QString("if a:\n    if b:\n        go()\n"));
        QCOMPARE(applyIntention("i|f a:\n    if b or c:\n        go()\n        stop()\n", "PyJoinIf"),
                 QString("if a and (b or c):\n    go()\n    stop()\n"));
        QCOMPARE(applyIntention("i|f a:\n    go()\nelif b:\n    pass\nelse:\n    pass\n", "PyInvertIfCondition"), QString("<none>"));
    }

    void conditionalExpressionsYieldsAndComprehensions() {
        QCOMPARE(applyIntention("    x = 1 i|f ok else 2\n", "PyTransformConditionalExpression"),
                 QString("    if ok:\n        x = 1\n    else:\n        x = 2\n"));
        QCOMPARE(applyIntention("def g(xs):\n    f|or x in xs:\n        yield x\n", "PyYieldFrom"),
                 QString("def g(xs):\n    yield from xs\n"));
        QCOMPARE(applyIntention("out = [f(x) f|or x in xs if x]\n", "PyReplaceListComprehensionWithFor"),
                 QString("out = []\nfor x in xs:\n    if x:\n        out.append(f(x))\n"));
    }

    void stringsChangeQuotesAndForms() {
        QCOMPARE(applyIntention("s = 'it\\'s |\"x\"'\n", "PyQuotedString"), QString("s = \"it's \\\"x\\\"\"\n"));
        QCOMPARE(applyIntention("s = \"\"\"a\nb|\"\"\"\n", "PyConvertTripleQuotedString"), QString("s = \"a\\nb\"\n"));
        QCOMPARE(applyIntention("s = 'a\\tb|'\n", "PyCopyStringLiteralToClipboard"), QString("a\tb"));
        QCOMPARE(applyIntention("s = f'{x}|'\n", "PyFStringToTString"), QString("s = t'{x}'\n"));
    }

    void formattingBecomesAnFString() {
        QCOMPARE(applyIntention("s = '%s is %d|' % (name, age)\n", "PyConvertToFString"), QString("s = f'{name} is {age:d}'\n"));
        QCOMPARE(applyIntention("s = '%r {x}|' % value\n", "PyConvertFormatOperatorToMethod"), QString("s = '{!r} {{x}}'.format(value)\n"));
        QCOMPARE(applyIntention("s = '{} and {k!r:>4}|'.format(a, k=b)\n", "PyConvertToFString"), QString("s = f'{a} and {b!r:>4}'\n"));
        QCOMPARE(applyIntention("s = 'n=' + str(n) |+ '!'\n", "PyStringConcatenationToFormat"), QString("s = f\"n={n}!\"\n"));
        QCOMPARE(applyIntention("s = '%(a)s|' % d\n", "PyConvertToFString"), QString("<none>"));
    }

    void collectionsAndDicts() {
        QCOMPARE(applyIntention("x = [1|]\n", "PyConvertLiteralToTuple"), QString("x = (1,)\n"));
        QCOMPARE(applyIntention("x = (|)\n", "PyConvertLiteralToSet"), QString("x = set()\n"));
        QCOMPARE(applyIntention("d = dict(a=1, b|=x)\n", "PyDictConstructorToLiteralForm"), QString("d = {\"a\": 1, \"b\": x}\n"));
        QCOMPARE(applyIntention("d = {'a': 1, |'b': 2}\n", "PyDictLiteralFormToConstructor"), QString("d = dict(a=1, b=2)\n"));
        QCOMPARE(applyIntention("d = {'class': 1|}\n", "PyDictLiteralFormToConstructor"), QString("<none>"));
    }

    void definitionsChangeShape() {
        QCOMPARE(applyIntention("    f = lamb|da x, y: x + y\n", "PyConvertLambdaToFunction"),
                 QString("    def f(x, y):\n        return x + y\n"));
        QCOMPARE(applyIntention("class A:\n    def na|me(self):\n        return 1\n\nprint(A().name())\n", "PyConvertMethodToProperty"),
                 QString("class A:\n    @property\n    def name(self):\n        return 1\n\nprint(A().name)\n"));
        QCOMPARE(applyIntention("class A:\n    @staticmethod\n    def he|lp(x):\n        return x\n\n    def g(self):\n        return self.help(1)\n",
                                "PyConvertStaticMethodToFunction"),
                 QString("class A:\n\n    def g(self):\n        return help(1)\n\n\ndef help(x):\n    return x\n"));
        QCOMPARE(applyIntention("x = [|]  # type: list[int]\n", "PyConvertTypeCommentToVariableAnnotation"), QString("x: list[int] = []\n"));
    }

    void docstringsAndParameters() {
        QCOMPARE(applyIntention("def f|(a, b=1, *args, **kw):\n    return a\n", "PyGenerateDocstring"),
                 QString("def f(a, b=1, *args, **kw):\n    \"\"\"\n\n    :param a:\n    :param b:\n    :param args:\n    :param kw:\n"
                         "    :return:\n    \"\"\"\n    return a\n"));
        je::IntentionContext google;
        google.docstringStyle = "google";
        QCOMPARE(applyIntention("class C:\n    def m|(self, x):\n        pass\n", "PyGenerateDocstring", google),
                 QString("class C:\n    def m(self, x):\n        \"\"\"\n\n        Args:\n            x:\n        \"\"\"\n        pass\n"));
        QCOMPARE(applyIntention("def f(a|):\n    \"\"\"Do.\n    \"\"\"\n", "SpecifyTypeInDocstring"),
                 QString("def f(a):\n    \"\"\"Do.\n    :type a: \n    \"\"\"\n"));
        QCOMPARE(applyIntention("def f|(**kw):\n    return kw['a'] + kw.get('b', 2)\n", "ConvertVariadicParam"),
                 QString("def f(a, b=2):\n    return a + b\n"));
        QCOMPARE(applyIntention("def f():\n    x = va|lue\n", "TypeAssertion"), QString("def f():\n    assert isinstance(value, )\n    x = value\n"));
    }

    void docstringOnEnterFillsTheStub() {
        const QString text = "def f(a):\n    \"\"\"\n    return a\n";
        const std::optional<je::IntentionOffer> stub = je::docstringOnEnter(text, 17, "rest");
        QVERIFY(stub.has_value());
        QCOMPARE(je::applySourceEdits(text, stub->edits),
                 QString("def f(a):\n    \"\"\"\n    \n    :param a:\n    :return:\n    \"\"\"\n    return a\n"));
        QCOMPARE(stub->caret, 22);
        QVERIFY(!je::docstringOnEnter("x = 1\n\"\"\"\n", 9, "rest").has_value());
    }

    void importsConvert() {
        QCOMPARE(applyIntention("from os.path import jo|in as j\nj(a, b)\n", "ImportFromToImport"), QString("import os.path\nos.path.join(a, b)\n"));
        QCOMPARE(applyIntention("import num|py as np\nnp.array(np.zeros(1))\n", "ImportToImportFrom"),
                 QString("from numpy import array, zeros\narray(zeros(1))\n"));
        QCOMPARE(applyIntention("import numpy as n|p\nnp.zeros(1)\n", "ImportToggleAlias"), QString("import numpy\nnumpy.zeros(1)\n"));
        je::IntentionContext context;
        context.projectRoot = "C:/p";
        context.filePath = "C:/p/src/pkg/sub/mod.py";
        QCOMPARE(applyIntention("from ..ut|il import x\n", "PyRelativeToAbsoluteImport", context), QString("from pkg.util import x\n"));
        QCOMPARE(applyIntention("from pkg.sub.o|ther import x\n", "PyAbsoluteToRelativeImport", context), QString("from .other import x\n"));
        QCOMPARE(applyIntention("from requests im|port get\n", "PyAbsoluteToRelativeImport", context), QString("<none>"));
    }

    void keywordArgumentsUseParameterNames() {
        const QString text = "f(1, b=2)\n";
        const je::PythonTree tree = je::parsePython(text);
        const QStringList names = je::keywordParameterNames({"a: int", "b: int = 0", "*args", "c"});
        QCOMPARE(names, (QStringList{"a", "b"}));
        QCOMPARE(je::applySourceEdits(text, je::addKeywordArgumentNames(tree.get(), text, 2, names)->edits), QString("f(a=1, b=2)\n"));
        QCOMPARE(je::applySourceEdits(text, je::removeKeywordArgumentNames(tree.get(), text, 2, names)->edits), QString("f(1, 2)\n"));
        QCOMPARE(je::keywordParameterNames({"x", "/", "y"}), (QStringList{"", "y"}));
        QCOMPARE(je::hoverVariableType("```python\n(variable) count: int\n```"), std::optional<QString>("int"));
        const QString assignment = "count = 0\n";
        const je::PythonTree assignmentTree = je::parsePython(assignment);
        QCOMPARE(je::applySourceEdits(assignment, je::annotateVariable(assignmentTree.get(), assignment, 2, "int")->edits),
                 QString("count: int = 0\n"));
    }

    void onlyApplicableIntentionsAreOffered() {
        const QStringList ids = offeredIds("x = 1|\n");
        QVERIFY(!ids.contains("PyFlipComparison"));
        QVERIFY(!ids.contains("PyDemorgan"));
    }

    void surroundUnwrapAndCompleteStatement() {
        const QString text = "def f():\n    a()\n    b()\n";
        const QList<je::IntentionOffer> options = je::pythonSurroundOptions(text, 13, 25);
        QCOMPARE(je::applySourceEdits(text, options.first().edits), QString("def f():\n    if :\n        a()\n        b()\n"));
        QCOMPARE(options.first().caret, 16);
        QCOMPARE(je::applySourceEdits("x = a + b\n", je::pythonSurroundOptions("x = a + b\n", 4, 9)[1].edits), QString("x = not (a + b)\n"));
        const QString wrapped = "if ok:\n    go()\nelse:\n    stop()\n";
        const je::PythonTree tree = je::parsePython(wrapped);
        const QList<je::IntentionOffer> unwrap = je::pythonUnwrapOptions(tree.get(), wrapped, 12);
        QCOMPARE(je::applySourceEdits(wrapped, unwrap.first().edits), QString("go()\n"));
        const je::IntentionOffer complete = je::pythonCompleteStatement("    if (a\n", 8);
        QCOMPARE(je::applySourceEdits("    if (a\n", complete.edits), QString("    if (a):\n        \n"));
    }

    void postfixTemplatesAndSelf() {
        const QString text = "    items.keys().for";
        const std::optional<je::PostfixExpansion> postfix = je::pythonPostfixAt(text, static_cast<int>(text.size()));
        QVERIFY(postfix.has_value());
        QCOMPARE(postfix->replaceFrom, 4);
        QCOMPARE(postfix->body, QString("for ${1:item} in items.keys():\n    $0"));
        QVERIFY(!je::pythonPostfixAt("x.nothing", 9).has_value());
        QCOMPARE(je::pythonMethodFirstParameter("class A:\n    def m(", 19), QString("self"));
        QCOMPARE(je::pythonMethodFirstParameter("class A:\n    @classmethod\n    def m(", 36), QString("cls"));
        QCOMPARE(je::pythonMethodFirstParameter("def m(", 6), QString());
    }
};

QTEST_GUILESS_MAIN(TestPythonIntentions)
#include "test_python_intentions.moc"
