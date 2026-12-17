#include "syntax/EmbeddedCode.h"

#include <QtTest>

class TestEmbeddedCode : public QObject {
    Q_OBJECT

private slots:
    void escapedQuotesAndUnicodeKeepSourceOffsets() {
        const QString source = QStringLiteral(R"({\"label\":\"hi\n\u2665\"})");
        const auto decoded = je::decodePythonString(source);
        QCOMPARE(decoded.text, QStringLiteral("{\"label\":\"hi\n♥\"}"));
        QCOMPARE(decoded.offsets.size(), decoded.text.size() + 1);
        QCOMPARE(decoded.offsets.last(), source.size());
        QCOMPARE(decoded.offsets[decoded.text.indexOf(u'♥')], source.indexOf("\\u2665"));
        QCOMPARE(je::decodePythonString(uR"(\d+\s\b\\)").text, QStringLiteral("\\d+\\s\b\\"));
    }

    void pythonStringsRoundTripWithDelimiters() {
        je::EmbeddedCode code;
        code.delimiter = "\"";
        const QString text = "{\n  \"title\": \"new\"\n}";
        auto edit = je::encodeFragment(code, text);
        QVERIFY2(edit.error.isEmpty(), qPrintable(edit.error));
        QCOMPARE(edit.replacement, R"({\n  \"title\": \"new\"\n})");
        QCOMPARE(je::decodePythonString(edit.replacement).text, text);
        code.delimiter = "\"\"\"";
        edit = je::encodeFragment(code, text);
        QCOMPARE(edit.replacement, text);
        edit = je::encodeFragment(code, "SELECT \"\"\"ending\"");
        QVERIFY(!edit.replacement.contains("\"\"\""));
        QCOMPARE(je::decodePythonString(edit.replacement).text, "SELECT \"\"\"ending\"");
    }

    void rawStringsRejectInvalidDelimiters() {
        je::EmbeddedCode code;
        code.delimiter = "'";
        code.host = je::EmbeddedCode::Host::RawPython;
        QCOMPARE(je::encodeFragment(code, "\\d+").replacement, "\\d+");
        QVERIFY(!je::encodeFragment(code, "hello\\").error.isEmpty());
        QVERIFY(!je::encodeFragment(code, "x'y").error.isEmpty());
        QVERIFY(!je::encodeFragment(code, "x\ny").error.isEmpty());
        QVERIFY(je::encodeFragment(code, "a\\'b").error.isEmpty());
    }

    void markdownKeepsClosingFenceOnItsOwnLine() {
        je::EmbeddedCode code;
        code.host = je::EmbeddedCode::Host::Fence;
        code.delimiter = "~~~";
        QCOMPARE(je::encodeFragment(code, "title").replacement, "title\n");
        QCOMPARE(je::encodeFragment(code, "line\n").replacement, "line\n");
        QVERIFY(!je::encodeFragment(code, "line\n  ~~~~\n").error.isEmpty());
    }

    void validatesJsonAndRegexBeforeApplying() {
        je::EmbeddedCode code;
        code.delimiter = "'";
        code.language = "json";
        QVERIFY(!je::encodeFragment(code, "{\"a\":}").error.isEmpty());
        QVERIFY(je::encodeFragment(code, "{\"a\":42}").error.isEmpty());
        code.language = "regex";
        QVERIFY(!je::encodeFragment(code, "[a").error.isEmpty());
        QCOMPARE(je::encodeFragment(code, "\\d+").replacement, "\\\\d+");
    }
};

QTEST_GUILESS_MAIN(TestEmbeddedCode)
#include "test_embedded_code.moc"
