#include "core/JsonPath.h"

#include <QtTest>

namespace {

const std::atomic_bool kRunning(false);

}  // namespace

class TestJsonPath : public QObject {
    Q_OBJECT

private slots:
    void validatesWholeJsonDocumentsWithoutLosingStringSyntax();
    void rejectsMalformedStringsNumbersAndContainers();
    void jsoncAllowsCommentsAndTrailingCommasOnlyWhenEnabled();
    void reportsLocationsAndHonoursCancellationAndNestingLimit();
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

QTEST_GUILESS_MAIN(TestJsonPath)
#include "test_json_path.moc"
