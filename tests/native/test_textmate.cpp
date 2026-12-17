#include "TextMateFixtures.h"
#include "syntax/TextMate.h"

#include <QElapsedTimer>
#include <QtTest>

namespace {

using Style = je::TokenStyle;

}  // namespace

class TestTextMate : public QObject {
    Q_OBJECT

private slots:
    void repositoryIncludesAndNestedRegionsCarryAcrossLines() {
        QString error;
        const auto grammar = je::TextMateGrammar::compile(kJson, &error);
        QVERIFY2(grammar, qPrintable(error));
        QCOMPARE(grammar->name(), QString("JNotes"));
        QCOMPARE(grammar->scopeName(), QString("source.jnotes"));
        QCOMPARE(grammar->fileTypes(), (QStringList{"jn", "JNotes"}));
        const std::atomic_bool token = false;
        const QString text = QStringLiteral("😀 let [text [42] /* end\nTODO let */ tail] end");
        const auto styles = grammar->highlight(text, token);
        QCOMPARE(styles.size(), text.size());
        QCOMPARE(styles.at(1), Style::None);
        QCOMPARE(styles.at(text.indexOf("let")), Style::Keyword);
        QCOMPARE(styles.at(text.indexOf("text")), Style::String);
        QCOMPARE(styles.at(text.indexOf("42")), Style::Number);
        QCOMPARE(styles.at(text.indexOf("/*")), Style::Punctuation);
        QCOMPARE(styles.at(text.indexOf("end")), Style::Comment);
        QCOMPARE(styles.at(text.indexOf("TODO")), Style::ConstantBuiltin);
        QCOMPARE(styles.at(text.lastIndexOf("let")), Style::Comment);
        QCOMPARE(styles.at(text.indexOf("*/")), Style::Punctuation);
        QCOMPARE(styles.at(text.indexOf("tail")), Style::String);
        QCOMPARE(styles.last(), Style::Keyword);
    }

    void plistCapturesUnicodeNamesAndDynamicClosingDelimiter() {
        QString error;
        const auto grammar = je::TextMateGrammar::compile(kXml, &error);
        QVERIFY2(grammar, qPrintable(error));
        QCOMPARE(grammar->name(), QString("J & E"));
        QCOMPARE(grammar->fileTypes(), QStringList{"je"});
        const std::atomic_bool token = false;
        const QString text = QStringLiteral("func 函式\n<<END\nfunc hidden\nEND\nfunc after");
        const auto styles = grammar->highlight(text, token);
        QCOMPARE(styles.size(), text.size());
        QCOMPARE(styles.first(), Style::Keyword);
        QCOMPARE(styles.at(text.indexOf(u'函')), Style::Function);
        QCOMPARE(styles.at(text.indexOf("hidden")), Style::String);
        QCOMPARE(styles.at(text.lastIndexOf("END")), Style::String);
        QCOMPARE(styles.last(), Style::Function);
    }

    void malformedEmptyAndOversizedGrammarsAreRejected() {
        for (const auto& input : invalidTextMateSources()) {
            QString error;
            QVERIFY(!je::TextMateGrammar::compile(input, &error));
            QVERIFY(!error.isEmpty());
        }
    }

    void nestedReferencesAndZeroWidthLineEndRestoreOuterScopes() {
        const auto grammar = je::TextMateGrammar::compile(kAnchors, nullptr);
        QVERIFY(grammar);
        const std::atomic_bool token = false;
        const QString text = "(a (b) # end\nc) end";
        const auto styles = grammar->highlight(text, token);
        QCOMPARE(styles.size(), text.size());
        QCOMPARE(styles.at(text.indexOf("end")), Style::Comment);
        QCOMPARE(styles.at(text.indexOf('c')), Style::String);
        QCOMPARE(styles.last(), Style::FunctionBuiltin);
        QVERIFY(grammar->highlight(QString(300000, 'a'), token).isEmpty());
    }

    void cancellationCyclesAndEmptyMatchesAreBounded() {
        const std::atomic_bool stop = true;
        const std::atomic_bool go = false;
        QVERIFY(!je::TextMateGrammar::compile(kJson, nullptr, &stop));
        const auto grammar = je::TextMateGrammar::compile(kCycles, nullptr);
        QVERIFY(grammar);
        const QString text(32000, 'a');
        QVERIFY(grammar->highlight(text, stop).isEmpty());
        QElapsedTimer clock;
        clock.start();
        const auto styles = grammar->highlight(text, go);
        QCOMPARE(styles.size(), text.size());
        QCOMPARE(styles.last(), Style::Keyword);
        QVERIFY(clock.elapsed() < 3000);
    }
};

QTEST_GUILESS_MAIN(TestTextMate)
#include "test_textmate.moc"
