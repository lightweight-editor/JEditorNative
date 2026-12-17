#include "syntax/SyntaxNavigation.h"
#include "syntax/SyntaxTree.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <tree_sitter/api.h>

namespace {

// 測試用的小型 Python 語法樹 / A small Python syntax tree for the tests.
class Parsed {
public:
    explicit Parsed(const QString& text) : text_(text), parser_(ts_parser_new()) {
        ts_parser_set_language(parser_, je::grammarFor("python"));
        tree_ = ts_parser_parse_string_encoding(parser_, nullptr, reinterpret_cast<const char*>(text_.utf16()),
                                                static_cast<uint32_t>(text_.size()) * 2, TSInputEncodingUTF16LE);
    }
    ~Parsed() {
        ts_tree_delete(tree_);
        ts_parser_delete(parser_);
    }
    Parsed(const Parsed&) = delete;
    Parsed& operator=(const Parsed&) = delete;
    const TSTree* tree() const { return tree_; }

private:
    QString text_;
    TSParser* parser_;
    TSTree* tree_;
};

}  // namespace

class TestSyntaxNavigation : public QObject {
    Q_OBJECT

private slots:
    void statementsSwapWithTheirSiblings() {
        const Parsed parsed("def f():\n    a = 1\n    if a:\n        b = 2\n    return a\n");
        const auto down = je::statementSwap(parsed.tree(), 1, 1);
        QVERIFY(down.has_value());
        QCOMPARE(down->first, (je::LineSpan{1, 1}));
        QCOMPARE(down->second, (je::LineSpan{2, 3}));
        const auto up = je::statementSwap(parsed.tree(), 4, -1);
        QCOMPARE(up->second, (je::LineSpan{2, 3}));
        QVERIFY(!je::statementSwap(parsed.tree(), 1, -1).has_value());
    }

    void argumentsSwapLeftAndRight() {
        const QString text = "f(alpha, beta, gamma)\n";
        const Parsed parsed(text);
        const auto right = je::elementSwap(parsed.tree(), 10, 1);
        QVERIFY(right.has_value());
        QCOMPARE(text.mid(right->firstStart, right->firstEnd - right->firstStart), QString("beta"));
        QCOMPARE(text.mid(right->secondStart, right->secondEnd - right->secondStart), QString("gamma"));
        const auto left = je::elementSwap(parsed.tree(), 3, -1);
        QVERIFY(!left.has_value());
    }

    void symbolsKnowTheirClass() {
        const QList<je::ProjectSymbol> symbols =
            je::scanPythonSymbols("class Shape:\n    def area(self):\n        pass\n\ndef helper():\n    pass\n", "C:/p/s.py");
        QCOMPARE(symbols.size(), 3);
        QCOMPARE(symbols[1].name, QString("area"));
        QCOMPARE(symbols[1].container, QString("Shape"));
        QCOMPARE(symbols[2].container, QString());
        QCOMPARE(symbols[2].line, 4);
    }

    void theIndexBuildsOnDemand() {
        QTemporaryDir dir;
        QFile file(dir.filePath("m.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("class A:\n    pass\n");
        file.close();
        je::SymbolIndex index;
        QSignalSpy ready(&index, &je::SymbolIndex::ready);
        QVERIFY(!index.ensure(dir.path(), {"m.py", "notes.txt"}));
        QVERIFY(ready.wait(5000));
        QVERIFY(index.ensure(dir.path(), {"m.py"}));
        QCOMPARE(index.symbols().size(), 1);
        index.markStale();
        QVERIFY(!index.isReady());
    }
};

QTEST_GUILESS_MAIN(TestSyntaxNavigation)
#include "test_syntax_navigation.moc"
