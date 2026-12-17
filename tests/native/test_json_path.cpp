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

QTEST_GUILESS_MAIN(TestJsonPath)
#include "test_json_path.moc"
