#include "core/JsonPath.h"

#include <QtTest>

namespace {

const std::atomic_bool kRunning(false);

QStringList values(const QString& text, const QString& expression) {
    const auto result = je::evaluateJsonPath(text, expression, false, kRunning);
    if (!result.ok()) {
        return {result.error.message};
    }
    QStringList selected;
    for (const auto& match : result.matches) {
        selected.append(text.mid(match.start, match.end - match.start));
    }
    return selected;
}

}  // namespace

class TestJsonPath : public QObject {
    Q_OBJECT

private slots:
    void validatesWholeJsonDocumentsWithoutLosingStringSyntax();
    void rejectsMalformedStringsNumbersAndContainers();
    void jsoncAllowsCommentsAndTrailingCommasOnlyWhenEnabled();
    void reportsLocationsAndHonoursCancellationAndNestingLimit();
    void queryPreservesExactSourceSpansEvenForDuplicateKeys();
    void normalizesQuotedUnicodeAndEscapedNamesForReuse();
    void selectsDescendantsWildcardsAndUnionsInStableOrder();
    void slicesClipBoundsAndSupportReverseAndMissingEndpoints();
    void queryRejectsMalformedSyntaxWithoutApplyingPartialPaths();
    void queryCapsTraversalIndexResultsAndPreviews();
    void outlineUsesRawUtf16ColumnsAndDecodedDisplayNames();
    void outlineStopsRetainingDetailsButValidatesTheRemainder();
    void outlineClipsNamesWithoutCuttingUnicodeOrChangingTheirRanges();
    void filterChecksReferencesExistenceAndLogicalPrecedence();
    void filterKeepsTypesAndDecimalPrecision();
    void filterRefusesScriptsMalformedTestsAndExcessiveWork();
    void filterUsesFirstDuplicateAndComparesOnlyScalars();
    void largeDocumentsAndCombinatorialExpansionFailWithoutPartialResults();
    void normalizedPathsRoundTripControlCharactersAndPunctuation();
};

void TestJsonPath::validatesWholeJsonDocumentsWithoutLosingStringSyntax() {
    const QStringList valid{
        "null", " true ", "false", "-0", "-3.40e+10", "1E-999", R"j("text\"\\\/\b\f\n\r\t")j",
        R"j({"same": 1, "same": 2, "\uD83D\uDE00": "🙂"})j",
        R"j([{"x":[true,false,null]}, {}, [], "/* not a comment */"])j"};
    QString error;
    for (const auto& text : valid) {
        error = "old message";
        QVERIFY2(je::validateJsonDocument(text, false, &error, kRunning), qPrintable(text + u' ' + error));
        QVERIFY(error.isEmpty());
    }
}

void TestJsonPath::rejectsMalformedStringsNumbersAndContainers() {
    const QStringList invalid{
        "", "  ", "nul", "null null", "1x", "+1", "1e", "01", "-01", ".1", "0.", "0e-", "NaN", "[1 2]",
        "[1,,2]", "[,]", "[1}", "[] []", "{", "{x:1}", R"j({"a" 1})j", R"j({"a":})j", R"j({"a":0 "b":2})j",
        R"j("bad\q")j", R"j("bad\u0ax7")j", R"j("\uDFFF")j", R"j("\uD800")j", R"j("\uD800\u0041")j",
        "\"bad\nline\"", "\"bad\tcontrol\"", u'"' + QString(QChar(0xDFFF)) + u'"', "/* no end", "[1 /*", "1 /", "{}*/"};
    for (const auto& text : invalid) {
        QString error;
        QVERIFY2(!je::validateJsonDocument(text, true, &error, kRunning), qPrintable(text));
        QVERIFY2(!error.isEmpty(), qPrintable(text));
    }
}

void TestJsonPath::jsoncAllowsCommentsAndTrailingCommasOnlyWhenEnabled() {
    const QStringList documents{
        "/* before */ [1, 2] // after", "[1,]", R"j({"a":false,})j",
        " { // first\r\n \"a\" /*key*/: [1, /* ok */ ], // last\n } \n"};
    for (const auto& text : documents) {
        QString error;
        QVERIFY2(je::validateJsonDocument(text, true, &error, kRunning), qPrintable(error));
        QVERIFY2(!je::validateJsonDocument(text, false, &error, kRunning), qPrintable(text));
        QVERIFY(!error.isEmpty());
    }
    QVERIFY(!je::validateJsonDocument("{/* only */,}", true, nullptr, kRunning));
    QVERIFY(!je::validateJsonDocument("/* only */", true, nullptr, kRunning));
}

void TestJsonPath::reportsLocationsAndHonoursCancellationAndNestingLimit() {
    QString error;
    QVERIFY(!je::validateJsonDocument("[\r\n  \"🙂\" ? ]", false, &error, kRunning));
    QVERIFY2(error.contains("line 2") && error.contains("column 8"), qPrintable(error));
    QVERIFY(!je::validateJsonDocument(QString(500, u'[') + QString(500, u']'), false, &error, kRunning));
    QVERIFY(!error.isEmpty());
    const std::atomic_bool cancelled(true);
    QVERIFY(!je::validateJsonDocument("{}", false, &error, cancelled));
    QVERIFY(error.isEmpty());
}

void TestJsonPath::queryPreservesExactSourceSpansEvenForDuplicateKeys() {
    const QString text = QString::fromUtf8(" /* heading */\r\n { \"🙂\": 0,\n  \"x\": \"é中\", \"x\": [ 2, /* a */ 3, ],\n } // end");
    const auto all = je::evaluateJsonPath(text, "$", true, kRunning);
    QVERIFY2(all.ok(), qPrintable(all.error.message));
    QCOMPARE(all.matches.size(), 1);
    const auto& root = all.matches.first();
    QCOMPARE(root.type, je::JsonPathType::Object);
    QCOMPARE(root.line, 2);
    QCOMPARE(root.start, text.indexOf(u'{'));
    QCOMPARE(root.end, text.indexOf(u'}') + 1);
    QCOMPARE(root.path, QString("$"));
    const auto result = je::evaluateJsonPath(text, "$.x", true, kRunning);
    QVERIFY2(result.ok(), qPrintable(result.error.message));
    QCOMPARE(result.matches.size(), 2);
    QCOMPARE(result.matches[0].type, je::JsonPathType::String);
    QCOMPARE(result.matches[0].line, 3);
    QCOMPARE(result.matches[0].start, text.indexOf(QString::fromUtf8("\"é中\"")));
    QCOMPARE(result.matches[0].end, result.matches[0].start + 4);
    QCOMPARE(result.matches[0].preview, QString::fromUtf8("\"é中\""));
    QCOMPARE(result.matches[0].path, QString("$['x']"));
    QCOMPARE(result.matches[1].type, je::JsonPathType::Array);
    QCOMPARE(result.matches[1].path, result.matches[0].path);
    QCOMPARE(text.mid(result.matches[1].start, result.matches[1].end - result.matches[1].start), QString("[ 2, /* a */ 3, ]"));
    QVERIFY(!je::evaluateJsonPath(text, "$.x", false, kRunning).ok());
}

void TestJsonPath::normalizesQuotedUnicodeAndEscapedNamesForReuse() {
    const QString text = QString::fromUtf8(R"j({"a.b":{"'\\\n": [1, {"\ud83d\ude42": "ok"}]}, "":null, "鍵":false})j");
    const QString expression = QString::fromUtf8(R"j($["a.b"]['\'\\\n'][-1]["🙂"])j");
    const auto result = je::evaluateJsonPath(text, expression, false, kRunning);
    QVERIFY2(result.ok(), qPrintable(result.error.message));
    QCOMPARE(result.matches.size(), 1);
    const auto match = result.matches.first();
    QCOMPARE(match.path, QString::fromUtf8(R"j($['a.b']['\'\\\n'][1]['🙂'])j"));
    const auto again = je::evaluateJsonPath(text, match.path, false, kRunning);
    QVERIFY2(again.ok(), qPrintable(again.error.message));
    QCOMPARE(again.matches.size(), 1);
    QCOMPARE(again.matches[0].start, match.start);
    QCOMPARE(again.matches[0].preview, QString("\"ok\""));
    QCOMPARE(values(text, "$['']"), QStringList{"null"});
    QCOMPARE(values(text, QString::fromUtf8("$.鍵")), QStringList{"false"});
}

void TestJsonPath::selectsDescendantsWildcardsAndUnionsInStableOrder() {
    const QString text = R"j({"a":[{"name":"x"},{"name":"y"}],"b":{"name":"z"},"name":true})j";
    QCOMPARE(values(text, "$..name"), (QStringList{"true", "\"x\"", "\"y\"", "\"z\""}));
    QCOMPARE(values(text, "$['b','a','b']..['name']"), (QStringList{"\"z\"", "\"x\"", "\"y\"", "\"z\""}));
    QCOMPARE(values(text, "$.a[*].name"), (QStringList{"\"x\"", "\"y\""}));
    QCOMPARE(values(text, "$.a.*.name"), (QStringList{"\"x\"", "\"y\""}));
    QCOMPARE(values(text, "$.a[1, -2, 1].name"), (QStringList{"\"y\"", "\"x\"", "\"y\""}));
    QCOMPARE(values(text, "$..[0].name"), QStringList{"\"x\""});
    QCOMPARE(values(text, "$.a[1000,-3]"), QStringList{});
    QCOMPARE(values(text, "$.name[0]"), QStringList{});
    QCOMPARE(values("true", "$"), QStringList{"true"});
}

void TestJsonPath::slicesClipBoundsAndSupportReverseAndMissingEndpoints() {
    const QString list = "[0,1,2,3,4,5]";
    QCOMPARE(values(list, "$[1:5:2]"), (QStringList{"1", "3"}));
    QCOMPARE(values(list, "$[ -3 : ]"), (QStringList{"3", "4", "5"}));
    QCOMPARE(values(list, "$[:-1:2]"), (QStringList{"0", "2", "4"}));
    QCOMPARE(values(list, "$[::-2]"), (QStringList{"5", "3", "1"}));
    QCOMPARE(values(list, "$[30:-10:-2]"), (QStringList{"5", "3", "1"}));
    QCOMPARE(values(list, "$[4:-1:-1]"), QStringList{});
    QCOMPARE(values(list, "$[::, -2]"), (QStringList{"0", "1", "2", "3", "4", "5", "4"}));
    QCOMPARE(values("[]", "$[::-1]"), QStringList{});
    QCOMPARE(values(list, "$[3:1]"), QStringList{});
}

void TestJsonPath::queryRejectsMalformedSyntaxWithoutApplyingPartialPaths() {
    const QStringList expressions{
        "", "foo", ".x", "$.", "$..", "$...x", "$[01]", "$[-]", "$[+1]", "$[::0]", "$[::1:]", "$[9999999999999]",
        "$[x]", "$['a',]", "$[]", "$[1,2", "$[1 -2]", "$.1", "$[\"x\\q\"]", "$.x()", "$.x ; echo invalid"};
    for (const auto& expression : expressions) {
        const auto result = je::evaluateJsonPath("[1,2]", expression, false, kRunning);
        QVERIFY2(!result.ok(), qPrintable(expression));
        QCOMPARE(result.error.source, je::JsonPathError::Source::Expression);
        QVERIFY(!result.error.message.isEmpty());
        QVERIFY(result.error.offset >= 0 && result.error.offset <= expression.size());
        QVERIFY(result.matches.isEmpty());
    }
}

void TestJsonPath::queryCapsTraversalIndexResultsAndPreviews() {
    const QString text = u'[' + QString("0,").repeated(1100) + QStringLiteral("1]");
    const auto wide = je::evaluateJsonPath(text, "$[*]", false, kRunning);
    QVERIFY(!wide.ok());
    QVERIFY(!wide.error.message.isEmpty() && wide.matches.isEmpty());
    QCOMPARE(values(text, "$[-1]"), QStringList{"1"});
    const auto huge = je::evaluateJsonPath(u'[' + QString("0,").repeated(210000) + QStringLiteral("1]"), "$", false, kRunning);
    QVERIFY(!huge.ok() && huge.matches.isEmpty());
    const auto deep = je::evaluateJsonPath("{}", u'$' + QString(".x").repeated(140), false, kRunning);
    QVERIFY(!deep.ok() && deep.matches.isEmpty());
    const auto preview = je::evaluateJsonPath(u'"' + QString(8192, u'x') + u'"', "$", false, kRunning);
    QVERIFY(preview.ok());
    QCOMPARE(preview.matches.size(), 1);
    QVERIFY(preview.matches[0].preview.size() <= 128);
    QCOMPARE(preview.matches[0].end, 8194);
    const std::atomic_bool cancel(true);
    const auto cancelled = je::evaluateJsonPath(text, "$[*]", false, cancel);
    QVERIFY(cancelled.cancelled && !cancelled.ok() && cancelled.matches.isEmpty());
}

void TestJsonPath::outlineUsesRawUtf16ColumnsAndDecodedDisplayNames() {
    const QString text = QString::fromUtf8("/* first */\r\n{\n  \"🙂\": {\n\"\\u95dc\\u9375\" /* key */: [\n 1, 2,\n],\n},\n\"🙂\":0, \"\":null,\n}");
    const auto result = je::jsonOutline(text, true, kRunning);
    QVERIFY2(result.error.message.isEmpty(), qPrintable(result.error.message));
    QCOMPARE(result.keys.size(), 4);
    QCOMPARE(result.keys[0].name, QString::fromUtf8("🙂"));
    QCOMPARE(result.keys[0].line, 2);
    QCOMPARE(result.keys[0].column, 3);
    QCOMPARE(result.keys[0].length, 2);
    QCOMPARE(result.keys[1].name, QString::fromUtf8("關鍵"));
    QCOMPARE(result.keys[1].line, 3);
    QCOMPARE(result.keys[1].column, 1);
    QCOMPARE(result.keys[1].length, 12);
    QCOMPARE(result.keys[2].line, 7);
    QCOMPARE(result.keys[3].name, QString());
    QCOMPARE(result.keys[3].column, 9);
    QCOMPARE(result.keys[3].length, 0);
    QCOMPARE(result.folds.size(), 3);
    QCOMPARE(result.folds[0].startLine, 3);
    QCOMPARE(result.folds[0].endLine, 5);
    QCOMPARE(result.folds[2].startLine, 1);
    QCOMPARE(result.folds[2].endLine, 8);
}

void TestJsonPath::outlineStopsRetainingDetailsButValidatesTheRemainder() {
    const QString text = u'[' + QString("{\n\"a\":1},").repeated(105000) + QStringLiteral("0]");
    const auto result = je::jsonOutline(text, false, kRunning);
    QVERIFY2(result.error.message.isEmpty(), qPrintable(result.error.message));
    QCOMPARE(result.keys.size(), 4096);
    QCOMPARE(result.folds.size(), 4096);
    const auto invalid = je::jsonOutline(text + u'}', false, kRunning);
    QVERIFY(!invalid.error.message.isEmpty());
    QVERIFY(invalid.keys.isEmpty() && invalid.folds.isEmpty());
    const std::atomic_bool cancelled(true);
    const auto stopped = je::jsonOutline(text, false, cancelled);
    QVERIFY(stopped.cancelled && stopped.keys.isEmpty() && stopped.folds.isEmpty());
}

void TestJsonPath::outlineClipsNamesWithoutCuttingUnicodeOrChangingTheirRanges() {
    const QString name = QString(255, u'x') + QString::fromUtf8("🙂") + QString(1024, u'y');
    const QString member = u'"' + name + QStringLiteral("\":1,");
    const QString text = u'{' + member.repeated(2048) + QStringLiteral("\"last\":0}");
    const auto result = je::jsonOutline(text, false, kRunning);
    QVERIFY(result.error.message.isEmpty());
    QVERIFY(!result.keys.isEmpty());
    qsizetype retained = 0;
    for (const auto& key : result.keys) {
        QVERIFY(key.name.size() <= 256);
        QVERIFY(key.name.isValidUtf16());
        QCOMPARE(key.length, name.size());
        retained += key.name.size();
    }
    QVERIFY(retained <= 256 * 1024);
}

void TestJsonPath::filterChecksReferencesExistenceAndLogicalPrecedence() {
    const QString text = QString::fromUtf8(R"j({"limit":12,"items":[
        {"price":9.99,"active":true,"name":"A","flag":null,"tags":["red","sale"]},
        {"price":12,"active":true,"name":"B","flag":false},
        {"price":6,"active":false,"name":"C","tags":["blue"]},
        {"name":"D","active":true,"display name":"風"}
    ]})j");
    QCOMPARE(values(text, "$.items[?(@.price < 12 && @.active == true)].name"), QStringList{"\"A\""});
    QCOMPARE(values(text, "$.items[?@['price'] < $.limit && @.active].name"), (QStringList{"\"A\"", "\"C\""}));
    QCOMPARE(values(text, "$.items[?(@.flag)].name"), (QStringList{"\"A\"", "\"B\""}));
    QCOMPARE(values(text, "$.items[?(@.flag == null)].name"), QStringList{"\"A\""});
    QCOMPARE(values(text, "$.items[?(!@.price)].name"), QStringList{"\"D\""});
    QCOMPARE(values(text, "$.items[?@.tags[-1] == 'sale'].name"), QStringList{"\"A\""});
    QCOMPARE(values(text, "$.items[?@.name == 'B' || @.price <= 10 && @.active == false].name"),
             (QStringList{"\"B\"", "\"C\""}));
    QCOMPARE(values(text, "$.items[?(!(@.price >= $.limit || !@.price) && @.active != false)].name"),
             QStringList{"\"A\""});
    QCOMPARE(values(text, "$..[?(@.active == false)].name"), QStringList{"\"C\""});
    QCOMPARE(values(text, "$.items[?(@[\"display name\"] == '\\u98a8')].name"), QStringList{"\"D\""});
    QCOMPARE(values(text, "$.items[?@.price < 7,0].name"), (QStringList{"\"C\"", "\"A\""}));
}

void TestJsonPath::filterKeepsTypesAndDecimalPrecision() {
    const QString text = R"j([false,0,-0,1.0,1e0,"1",null,1.0001,9007199254740992,9007199254740993,1e400,-1e-400])j";
    QCOMPARE(values(text, "$[?@ == 0]"), (QStringList{"0", "-0"}));
    QCOMPARE(values(text, "$[?@ == 1]"), (QStringList{"1.0", "1e0"}));
    QCOMPARE(values(text, "$[?@ == '1']"), QStringList{"\"1\""});
    QCOMPARE(values(text, "$[?@ > 9007199254740992]"), (QStringList{"9007199254740993", "1e400"}));
    QCOMPARE(values(text, "$[?@ < 0]"), QStringList{"-1e-400"});
    QCOMPARE(values(text, "$[?@ >= 1.00010 && @ <= 1.001]"), QStringList{"1.0001"});
    QCOMPARE(values(R"j(["a","B","z","x\n"])j", R"j($[?@ >= 'x'])j"), (QStringList{"\"z\"", "\"x\\n\""}));
    QCOMPARE(values(R"j({"a":1,"b":2})j", "$[?@ == 2]"), QStringList{"2"});
    QCOMPARE(values(R"j([{"a":1,"b":1},{"a":1,"b":0}])j", "$[?@.a == @.b].b"), QStringList{"1"});
}

void TestJsonPath::filterRefusesScriptsMalformedTestsAndExcessiveWork() {
    const QStringList invalid{
        "$[?]", "$[?(@.price < )]", "$[?(@.price = 1)]", "$[?(@.price === 1)]", "$[?(@.name =~ /a/)]",
        "$[?(@.x || )]", "$[?@..x]", "$[?@.x[*]]", "$[?true]", "$[?(@.flag]", "$[?call(@)]",
        "$[?@.x && alert(1)]", "$[?(@.x); return true]", "$[?@ == 01]", "$[?@ == '\\q']",
        QString("$[?") + QString(80, u'(') + u'@' + QString(80, u')') + u']'};
    for (const auto& expression : invalid) {
        const auto result = je::evaluateJsonPath("[1]", expression, false, kRunning);
        QVERIFY2(!result.ok(), qPrintable(expression));
        QCOMPARE(result.error.source, je::JsonPathError::Source::Expression);
        QVERIFY(!result.error.message.isEmpty() && result.matches.isEmpty());
    }
    const QString text = u'[' + QString("0,").repeated(5000) + QStringLiteral("1]");
    const auto expensive = je::evaluateJsonPath(text, "$[?(@ < $[2500])]", false, kRunning);
    QVERIFY(!expensive.ok() && expensive.matches.isEmpty());
    QVERIFY2(expensive.error.message.contains("expensive"), qPrintable(expensive.error.message));
    const auto oversized = je::evaluateJsonPath("[1e99999999999999]", "$[?@ > 0]", false, kRunning);
    QVERIFY(!oversized.ok() && !oversized.error.message.isEmpty());
    QCOMPARE(values("[1e99999999999999]", "$[?@ || @ > 0]"), QStringList{"1e99999999999999"});
}

void TestJsonPath::filterUsesFirstDuplicateAndComparesOnlyScalars() {
    const QString text = R"j([{"a":1,"a":2,"amount":-0.124},{"a":2,"amount":-3e-2}])j";
    QCOMPARE(values(text, "$[?@.a == 1].a"), (QStringList{"1", "2"}));
    QCOMPARE(values(text, "$[?@.amount > -0.1].amount"), QStringList{"-3e-2"});
    QCOMPARE(values(text, "$[?@.amount < -0.1].amount"), QStringList{"-0.124"});
    const QString escaped = R"j(["\uE000","\uD83D\uDE42"])j";
    const QStringList expected{R"j("\uD83D\uDE42")j"};
    QCOMPARE(values(escaped, "$[?@ > '\\ue000']"), expected);
    const auto composite = je::evaluateJsonPath("[[1],[1]]", "$[?@ == $[0]]", false, kRunning);
    QVERIFY(!composite.ok() && !composite.error.message.isEmpty());
    QVERIFY(composite.matches.isEmpty());
}

void TestJsonPath::largeDocumentsAndCombinatorialExpansionFailWithoutPartialResults() {
    const QString tree = QString(18, u'[') + QString(18, u']');
    const QString query = u'$' + QString("[*,*]").repeated(17);
    const auto repeated = je::evaluateJsonPath(tree, query, false, kRunning);
    QVERIFY(!repeated.ok() && repeated.matches.isEmpty());
    QVERIFY(repeated.error.message.contains("32768"));
    const QString large = u'"' + QString(4 * 1024 * 1024, u'x') + u'"';
    const auto oversized = je::evaluateJsonPath(large, "$", false, kRunning);
    QVERIFY(!oversized.ok() && oversized.matches.isEmpty());
    QVERIFY(je::validateJsonDocument(large, false, nullptr, kRunning));
    const QString longKey = QStringLiteral("{\"") + QString(2048, u'y') + QStringLiteral("\":0}");
    const auto path = je::evaluateJsonPath(longKey, "$.*", false, kRunning);
    QVERIFY(!path.ok() && path.matches.isEmpty());
    const auto tooLong = je::evaluateJsonPath("{}", u'$' + QString(2048, u' '), false, kRunning);
    QVERIFY(!tooLong.ok() && tooLong.error.source == je::JsonPathError::Source::Expression);
}

void TestJsonPath::normalizedPathsRoundTripControlCharactersAndPunctuation() {
    const QString text = R"j({"alpha":1,"a\nb":false,"\u0000":"zero","'\"\\":"quotes","[]":{"#":null}})j";
    const auto result = je::evaluateJsonPath(text, "$..*", false, kRunning);
    QVERIFY2(result.ok(), qPrintable(result.error.message));
    QCOMPARE(result.matches.size(), 6);
    for (const auto& match : result.matches) {
        const auto again = je::evaluateJsonPath(text, match.path, false, kRunning);
        QVERIFY2(again.ok(), qPrintable(match.path + again.error.message));
        QCOMPARE(again.matches.size(), 1);
        QCOMPARE(again.matches.first().start, match.start);
        QCOMPARE(again.matches.first().end, match.end);
    }
}

QTEST_GUILESS_MAIN(TestJsonPath)
#include "test_json_path.moc"
