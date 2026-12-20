#include "syntax/StructuralSearch.h"

#include <QtTest>

#include <algorithm>

namespace {

je::StructuralSearch compiled(const QString& search, const QString& replacement = {},
                              const QList<je::StructuralVariable>& variables = {}, const QString& target = {}) {
    QString error;
    const auto result = je::StructuralSearch::compile({{}, search, replacement, variables, target}, &error);
    if (!result) {
        qFatal("%s", qPrintable(error));
    }
    return *result;
}

QStringList matchedTexts(const je::StructuralSearch& search, const QString& source, const je::StructuralScope& scope = {}) {
    QStringList texts;
    for (const auto& match : search.findMatches(source, scope)) {
        texts.append(source.mid(match.start, match.end - match.start));
    }
    return texts;
}

QString compileError(const je::StructuralTemplate& spec) {
    QString error;
    return je::StructuralSearch::compile(spec, &error) ? QString() : error;
}

je::StructuralVariable variable(const QString& name, int minCount, int maxCount, const QString& regex = {}, bool invert = false) {
    return {name, regex, invert, minCount, maxCount};
}

// 把所有符合處換成取代結果（由後往前），就像套用到檔案 / Replace every match from the end, as applied to a file.
QString replaced(const je::StructuralSearch& search, QString source) {
    je::StructuralScope scope;
    scope.nested = false;
    auto matches = search.findMatches(source, scope);
    std::reverse(matches.begin(), matches.end());
    for (const auto& match : matches) {
        source.replace(match.start, match.end - match.start, search.replacementFor(source, match));
    }
    return source;
}

constexpr int kUnlimited = je::StructuralVariable::kUnlimited;

}  // namespace

class TestStructuralSearch : public QObject {
    Q_OBJECT

private slots:
    void comparisonWithNone() {
        const auto search = compiled(QStringLiteral("$x$ == None"));
        const QString source = QStringLiteral("if a == None:\n    pass\nx = foo(b) == None\ny = a is None\nz = a != None\n");
        QCOMPARE(matchedTexts(search, source), (QStringList{QStringLiteral("a == None"), QStringLiteral("foo(b) == None")}));
    }

    void whitespaceCommentsAndParenthesesDoNotMatter() {
        const auto search = compiled(QStringLiteral("$x$ == None"));
        const QString source = QStringLiteral("a==None\nb  ==  None  # note\n(c) == (None)\nd == (\n    None\n)\n");
        QCOMPARE(matchedTexts(search, source).size(), 4);
    }

    void templateIndentationIsIgnored() {
        const auto search = compiled(QStringLiteral("\n    if $c$:\n        $body$\n"));
        QCOMPARE(matchedTexts(search, QStringLiteral("if ok:\n    run()\n")).size(), 1);
    }

    void argumentListVariables() {
        const auto search = compiled(QStringLiteral("print($args$)"));
        const QString source = QStringLiteral("print()\nprint(1, 2, sep='')\nprint(x,)\npprint(1)\nlogger.print(2)\n");
        QCOMPARE(matchedTexts(search, source),
                 (QStringList{QStringLiteral("print()"), QStringLiteral("print(1, 2, sep='')"), QStringLiteral("print(x,)")}));
    }

    void countConstraints() {
        const QString source = QStringLiteral("f()\nf(1)\nf(1, 2)\n");
        QCOMPARE(matchedTexts(compiled(QStringLiteral("f($a$)")), source), QStringList{QStringLiteral("f(1)")});
        const auto any = compiled(QStringLiteral("f($a$)"), {}, {variable(QStringLiteral("a"), 0, kUnlimited)});
        QCOMPARE(matchedTexts(any, source).size(), 3);
        const auto upToOne = compiled(QStringLiteral("f($a$)"), {}, {variable(QStringLiteral("a"), 0, 1)});
        QCOMPARE(matchedTexts(upToOne, source), (QStringList{QStringLiteral("f()"), QStringLiteral("f(1)")}));
        const auto split = compiled(QStringLiteral("f($a$, $b$)"), {},
                                    {variable(QStringLiteral("a"), 1, 1), variable(QStringLiteral("b"), 1, 1)});
        QCOMPARE(matchedTexts(split, source), QStringList{QStringLiteral("f(1, 2)")});
    }

    void repeatedVariableMatchesIdenticalText() {
        const auto search = compiled(QStringLiteral("$a$ == $a$"));
        const QString source = QStringLiteral("x == x\nx == y\nf(1) == f(1)\n");
        QCOMPARE(matchedTexts(search, source), (QStringList{QStringLiteral("x == x"), QStringLiteral("f(1) == f(1)")}));
    }

    void textConstraint() {
        const QString source = QStringLiteral("get_x(1)\nset_x(1)\nget_y()\n");
        const auto getters = compiled(QStringLiteral("$f$($args$)"), {}, {variable(QStringLiteral("f"), 1, 1, QStringLiteral("get_.*"))});
        QCOMPARE(matchedTexts(getters, source), (QStringList{QStringLiteral("get_x(1)"), QStringLiteral("get_y()")}));
        const auto others =
            compiled(QStringLiteral("$f$($args$)"), {}, {variable(QStringLiteral("f"), 1, 1, QStringLiteral("get_.*"), true)});
        QCOMPARE(matchedTexts(others, source), QStringList{QStringLiteral("set_x(1)")});
        // 文字條件要整段符合 / The text constraint must match the whole text.
        const auto partial = compiled(QStringLiteral("$f$($args$)"), {}, {variable(QStringLiteral("f"), 1, 1, QStringLiteral("get"))});
        QVERIFY(matchedTexts(partial, source).isEmpty());
    }

    void statementsInABlock() {
        const auto search = compiled(QStringLiteral("for $i$ in range(len($seq$)):\n    $body$"));
        const QString source =
            QStringLiteral("for i in range(len(items)):\n    print(i)\n    total += i\nfor i in range(10):\n    pass\n");
        const auto matches = search.findMatches(source);
        QCOMPARE(matches.size(), 1);
        const auto body = std::find_if(matches.first().bindings.cbegin(), matches.first().bindings.cend(),
                                       [](const je::StructuralBinding& binding) { return binding.name == QStringLiteral("body"); });
        QVERIFY(body != matches.first().bindings.cend());
        QCOMPARE(source.mid(body->start, body->end - body->start), QStringLiteral("print(i)\n    total += i"));
    }

    void functionDefinitions() {
        const auto search = compiled(QStringLiteral("def $f$($params$): $body$"));
        const QString source = QStringLiteral(
            "def one():\n    return 1\n\ndef two(a, b=2):\n    x = a\n    return x\n\nasync def three():\n    pass\n");
        QCOMPARE(matchedTexts(search, source).size(), 2);
    }

    void bareExcept() {
        const auto search = compiled(QStringLiteral("try:\n    $body$\nexcept:\n    $handler$"));
        const QString source = QStringLiteral(
            "try:\n    run()\nexcept:\n    pass\ntry:\n    run()\nexcept ValueError:\n    pass\n");
        QCOMPARE(matchedTexts(search, source).size(), 1);
    }

    void statementSequence() {
        const auto search = compiled(QStringLiteral("$x$ = 1\nprint($x$)"));
        const QString source = QStringLiteral("def f():\n    a = 1\n    print(a)\n    b = 1\n    print(c)\n");
        QCOMPARE(matchedTexts(search, source), QStringList{QStringLiteral("a = 1\n    print(a)")});
    }

    void stringsCompareTheirText() {
        const auto search = compiled(QStringLiteral("print(\"a\")"));
        const QString source = QStringLiteral("print(\"a\")\nprint( \"a\" )\nprint('a')\nprint(\"b\")\n");
        QCOMPARE(matchedTexts(search, source).size(), 2);
    }

    void targetVariable() {
        const auto search = compiled(QStringLiteral("$obj$.append($item$)"), {}, {}, QStringLiteral("item"));
        QCOMPARE(matchedTexts(search, QStringLiteral("values.append(x + 1)\n")), QStringList{QStringLiteral("x + 1")});
    }

    void selectionScope() {
        const auto search = compiled(QStringLiteral("$x$ == None"));
        const QString source = QStringLiteral("a == None\nb == None\n");
        je::StructuralScope scope;
        scope.start = static_cast<int>(source.indexOf(u'b'));
        QCOMPARE(matchedTexts(search, source, scope), QStringList{QStringLiteral("b == None")});
        scope.start = 0;
        scope.end = static_cast<int>(source.indexOf(u'\n'));
        QCOMPARE(matchedTexts(search, source, scope), QStringList{QStringLiteral("a == None")});
    }

    void nestedMatches() {
        const auto search = compiled(QStringLiteral("f($a$)"));
        const QString source = QStringLiteral("f(f(x))\n");
        QCOMPARE(matchedTexts(search, source), (QStringList{QStringLiteral("f(f(x))"), QStringLiteral("f(x)")}));
        je::StructuralScope scope;
        scope.nested = false;
        QCOMPARE(matchedTexts(search, source, scope), QStringList{QStringLiteral("f(f(x))")});
    }

    void cancelledSearchFindsNothing() {
        const std::atomic_bool cancel = true;
        je::StructuralScope scope;
        scope.cancel = &cancel;
        QVERIFY(matchedTexts(compiled(QStringLiteral("$x$ == None")), QStringLiteral("a == None\n"), scope).isEmpty());
    }

    void replacementKeepsIndentation() {
        const auto search = compiled(QStringLiteral("for $i$ in range(len($seq$)):\n    $body$"),
                                     QStringLiteral("for $i$, _ in enumerate($seq$):\n    $body$"));
        const QString source = QStringLiteral("def g():\n    for i in range(len(items)):\n        print(i)\n        total += i\n");
        QCOMPARE(replaced(search, source),
                 QStringLiteral("def g():\n    for i, _ in enumerate(items):\n        print(i)\n        total += i\n"));
    }

    void replacementReindentsMovedBlocks() {
        const auto search = compiled(QStringLiteral("if $c$:\n    $body$"), QStringLiteral("if not $c$:\n    pass\nelse:\n    $body$"));
        const QString source = QStringLiteral("class A:\n    def f(self):\n        if ok:\n            a()\n            if b:\n                c()\n");
        const QString expected = QStringLiteral(
            "class A:\n    def f(self):\n        if not ok:\n            pass\n        else:\n            a()\n            if b:\n"
            "                c()\n");
        QCOMPARE(replaced(search, source), expected);
    }

    void replacementDropsEmptyVariableLines() {
        const auto search = compiled(QStringLiteral("for $x$ in $xs$:\n    $before$\n    $s$ += $p$\n    $after$"),
                                     QStringLiteral("for $x$ in $xs$:\n    $before$\n    parts.append($p$)\n    $after$"));
        QCOMPARE(replaced(search, QStringLiteral("for x in xs:\n    s += x\n")), QStringLiteral("for x in xs:\n    parts.append(x)\n"));
    }

    void simpleReplacements() {
        QCOMPARE(replaced(compiled(QStringLiteral("$a$ == None"), QStringLiteral("$a$ is None")), QStringLiteral("if x.y == None:\n")),
                 QStringLiteral("if x.y is None:\n"));
        QCOMPARE(replaced(compiled(QStringLiteral("len($x$) == 0"), QStringLiteral("not $x$")), QStringLiteral("ok = len(items) == 0\n")),
                 QStringLiteral("ok = not items\n"));
    }

    void crlfSourcesGiveLfReplacements() {
        const auto search = compiled(QStringLiteral("for $i$ in range(len($seq$)):\n    $body$"),
                                     QStringLiteral("for $i$ in enumerate($seq$):\n    $body$"));
        const QString source = QStringLiteral("for i in range(len(xs)):\r\n    a(i)\r\n    b(i)\r\n");
        const auto matches = search.findMatches(source);
        QCOMPARE(matches.size(), 1);
        QCOMPARE(search.replacementFor(source, matches.first()), QStringLiteral("for i in enumerate(xs):\n    a(i)\n    b(i)"));
    }

    void invalidTemplates() {
        QVERIFY(!compileError({{}, QString(), {}, {}, {}}).isEmpty());
        QVERIFY(!compileError({{}, QStringLiteral("def ("), {}, {}, {}}).isEmpty());
        QVERIFY(!compileError({{}, QStringLiteral("$a$ == None"), QStringLiteral("$b$ is None"), {}, {}}).isEmpty());
        QVERIFY(!compileError({{}, QStringLiteral("$a$ == None"), {}, {}, QStringLiteral("b")}).isEmpty());
        QVERIFY(!compileError({{}, QStringLiteral("$a$ == None"), {}, {variable(QStringLiteral("a"), 1, 1, QStringLiteral("("))}, {}})
                     .isEmpty());
        QVERIFY(!compileError({{}, QStringLiteral("f($a$)"), {}, {variable(QStringLiteral("a"), 2, 1)}, {}}).isEmpty());
        QVERIFY(compileError({{}, QStringLiteral("$a$ == None"), QStringLiteral("$a$ is None"), {}, QStringLiteral("a")}).isEmpty());
    }

    void defaultCounts() {
        const auto variables = je::defaultStructuralVariables(QStringLiteral("def $f$($params$):\n    $body$\n    len($x$)\n    print($args$)"));
        QCOMPARE(variables.size(), 5);
        const QList<int> minimums{1, 0, 0, 1, 0};
        const QList<int> maximums{1, kUnlimited, kUnlimited, 1, kUnlimited};
        for (qsizetype i = 0; i < variables.size(); ++i) {
            QCOMPARE(variables.at(i).minCount, minimums.at(i));
            QCOMPARE(variables.at(i).maxCount, maximums.at(i));
        }
        QCOMPARE(je::structuralVariableNames(QStringLiteral("$a$ + $b$ + $a$")), (QStringList{QStringLiteral("a"), QStringLiteral("b")}));
    }

    void builtinTemplates() {
        const auto templates = je::builtinStructuralTemplates();
        QVERIFY(templates.size() >= 5);
        for (const auto& entry : templates) {
            QVERIFY2(compileError(entry).isEmpty(), qPrintable(entry.name));
        }
        const QString loop = QStringLiteral(
            "result = ''\nfor n in numbers:\n    if n:\n        continue\n    result += str(n)\n    count += 1\n");
        const auto concatenation = std::find_if(templates.cbegin(), templates.cend(), [](const je::StructuralTemplate& entry) {
            return entry.search.contains(QStringLiteral("+="));
        });
        QVERIFY(concatenation != templates.cend());
        QCOMPARE(matchedTexts(*je::StructuralSearch::compile(*concatenation, nullptr), loop).size(), 1);
    }

    void savedTemplatesRoundTrip() {
        const QList<je::StructuralTemplate> templates{
            {QStringLiteral("Mine"), QStringLiteral("f($a$)"), QStringLiteral("g($a$)"),
             {variable(QStringLiteral("a"), 0, kUnlimited, QStringLiteral("x.*"), true)}, QStringLiteral("a")},
            {QStringLiteral("Other"), QStringLiteral("$x$ == None"), {}, {}, {}}};
        QCOMPARE(je::loadStructuralTemplates(je::saveStructuralTemplates(templates)), templates);
        QVERIFY(je::loadStructuralTemplates("not json").isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestStructuralSearch)
#include "test_structural_search.moc"
