#include "syntax/DocumentMirror.h"
#include "syntax/HighlightQuery.h"
#include "syntax/SyntaxTree.h"

#include <QSignalSpy>
#include <QTextCursor>
#include <QTextDocument>
#include <QtTest>

#include <tree_sitter/api.h>

#include <cstdlib>

namespace {

// 某個字串在文字中的位置被上了什麼樣式（最後一個蓋過前面的）
// The style the last covering span gives the first occurrence of a word.
je::TokenStyle styleOf(const je::SyntaxTree& tree, const QString& word, int occurrence = 0) {
    const QString& text = tree.text();
    qsizetype at = -1;
    for (int i = 0; i <= occurrence; ++i) {
        at = text.indexOf(word, at + 1);
    }
    je::TokenStyle style = je::TokenStyle::None;
    const auto spans = je::highlightQueryFor("python")->spans(tree.tree(), text, 0, static_cast<int>(text.size()));
    for (const je::HighlightSpan& span : spans) {
        if (span.start <= at && at < span.end) {
            style = span.style;
        }
    }
    return style;
}

}  // namespace

class TestSyntax : public QObject {
    Q_OBJECT

private slots:
    void captureNamesMapByTheirLongestKnownPrefix() {
        QCOMPARE(je::styleForCapture(u"keyword"), je::TokenStyle::Keyword);
        QCOMPARE(je::styleForCapture(u"function.builtin"), je::TokenStyle::FunctionBuiltin);
        QCOMPARE(je::styleForCapture(u"function.method"), je::TokenStyle::Function);
        QCOMPARE(je::styleForCapture(u"string.special"), je::TokenStyle::String);
        QCOMPARE(je::styleForCapture(u"keywordish"), je::TokenStyle::None);
    }

    void theMirrorFollowsEditsAndReportsPoints() {
        QTextDocument document;
        document.setPlainText("ab\ncd");
        je::DocumentMirror mirror(&document);
        QSignalSpy changed(&mirror, &je::DocumentMirror::changed);
        QTextCursor cursor(&document);
        cursor.setPosition(1);
        cursor.setPosition(4, QTextCursor::KeepAnchor);
        cursor.insertText("X\nY\nZ");
        QCOMPARE(mirror.text(), document.toPlainText());
        QCOMPARE(mirror.revision(), 1);
        QCOMPARE(changed.size(), 1);
        const auto change = changed.first().first().value<je::DocumentChange>();
        QCOMPARE(change.position, 1);
        QCOMPARE(change.removedText, QString("b\nc"));
        QCOMPARE(change.oldEnd.row, 1);
        QCOMPARE(change.oldEnd.column, 1);
        QCOMPARE(change.newEnd.row, 2);
        QCOMPARE(change.newEnd.column, 1);
    }

    void formattingOnlyChangesAreNotReported() {
        QTextDocument document;
        document.setPlainText("hello");
        je::DocumentMirror mirror(&document);
        QSignalSpy changed(&mirror, &je::DocumentMirror::changed);
        QTextCursor cursor(&document);
        cursor.select(QTextCursor::Document);
        QTextCharFormat bold;
        bold.setFontWeight(QFont::Bold);
        cursor.mergeCharFormat(bold);
        QCOMPARE(changed.size(), 0);
        QCOMPARE(mirror.text(), QString("hello"));
        mirror.resynchronise();
        QCOMPARE(mirror.revision(), 0);
        cursor.insertText("world");
        QCOMPARE(mirror.revision(), 1);
        document.undo();
        QCOMPARE(mirror.revision(), 2);
    }

    void thePythonQueryCompilesAndColoursTheUsualSuspects() {
        QVERIFY(je::highlightQueryFor("python") != nullptr);
        QTextDocument document;
        document.setPlainText("import os\n\nclass Box:\n    def size(self):\n        return len(\"x\")  # note\n");
        je::DocumentMirror mirror(&document);
        je::SyntaxTree tree(&mirror, je::grammarFor("python"));
        QCOMPARE(styleOf(tree, "import"), je::TokenStyle::Keyword);
        QCOMPARE(styleOf(tree, "Box"), je::TokenStyle::Type);
        QCOMPARE(styleOf(tree, "size"), je::TokenStyle::Function);
        QCOMPARE(styleOf(tree, "self"), je::TokenStyle::VariableBuiltin);
        QCOMPARE(styleOf(tree, "len"), je::TokenStyle::FunctionBuiltin);
        QCOMPARE(styleOf(tree, "\"x\""), je::TokenStyle::String);
        QCOMPARE(styleOf(tree, "# note"), je::TokenStyle::Comment);
    }

    void anIncrementalEditMatchesAFreshParse() {
        QTextDocument document;
        // 結尾有一個落單的三引號；在開頭補上另一個，中間的程式碼就全變成字串
        // A stray triple quote at the end; adding one at the top turns all the code between into a string.
        document.setPlainText("x = 1\ny = 2\n\"\"\"\n");
        je::DocumentMirror mirror(&document);
        je::SyntaxTree tree(&mirror, je::grammarFor("python"));
        QCOMPARE(styleOf(tree, "y"), je::TokenStyle::Variable);
        QSignalSpy invalidated(&tree, &je::SyntaxTree::rangeInvalidated);
        QTextCursor cursor(&document);
        cursor.setPosition(0);
        cursor.insertText("\"\"\"\n");
        // 語法樹必須回報這段結構改變的範圍 / The tree must report the range whose structure changed.
        QVERIFY(invalidated.size() >= 1);
        QCOMPARE(styleOf(tree, "y"), je::TokenStyle::String);

        QTextDocument fresh;
        fresh.setPlainText(document.toPlainText());
        je::DocumentMirror freshMirror(&fresh);
        je::SyntaxTree freshTree(&freshMirror, je::grammarFor("python"));
        char* incremental = ts_node_string(ts_tree_root_node(tree.tree()));
        char* reparsed = ts_node_string(ts_tree_root_node(freshTree.tree()));
        QCOMPARE(QByteArray(incremental), QByteArray(reparsed));
        free(incremental);
        free(reparsed);
    }

    // 長文件分段剖析：打字立刻返回，期間再打字會重新開始，最後的結果和一次剖析完全相同
    // A long document is parsed in slices. Typing returns at once, more typing starts over, and the result equals a
    // parse in one go.
    void aLongDocumentIsParsedInSlices() {
        QTextDocument document;
        document.setPlainText(QString("def size(value):\n    return [value, len(value)]\n\n").repeated(20000));
        je::DocumentMirror mirror(&document);
        je::SyntaxTree tree(&mirror, je::grammarFor("python"));
        QVERIFY(tree.isParsing() && tree.tree() == nullptr);
        QSignalSpy invalidated(&tree, &je::SyntaxTree::rangeInvalidated);
        QTRY_VERIFY_WITH_TIMEOUT(!tree.isParsing(), 30000);
        QCOMPARE(invalidated.size(), 1);
        QCOMPARE(invalidated.first().at(1).toInt(), static_cast<int>(mirror.text().size()));
        QTextCursor cursor(&document);
        // 沒關好的三引號讓後面整份重新剖析 / An open triple quote makes everything after it parse again.
        cursor.insertText("\"\"\"\n");
        QVERIFY(tree.isParsing());
        QVERIFY(tree.tree() != nullptr);  // 舊的樹還能用 / The previous tree remains usable.
        QCoreApplication::processEvents();
        cursor.insertText("name\n");
        cursor.insertText("\"\"\"\n");
        cursor.setPosition(0);
        cursor.insertText("import os\n");
        QTRY_VERIFY_WITH_TIMEOUT(!tree.isParsing(), 30000);
        const auto shape = [](const TSTree* parsed) {
            char* text = ts_node_string(ts_tree_root_node(parsed));
            const QByteArray copy(text);
            free(text);
            return copy;
        };
        je::SyntaxTree fresh(&mirror, je::grammarFor("python"));
        QVERIFY(fresh.isParsing());
        QCOMPARE(shape(tree.tree()), shape(fresh.completeTree()));
        QVERIFY(!fresh.isParsing());
        // 換掉整份文件時，進行中的剖析直接作廢 / Replacing the document drops a parse in progress.
        cursor.insertText("x = 1\n");
        document.setPlainText("y = 2\n");
        QVERIFY(!tree.isParsing());
        QCOMPARE(styleOf(tree, "2"), je::TokenStyle::Number);
    }

    void nonAsciiTextKeepsPositionsInUtf16Units() {
        QTextDocument document;
        document.setPlainText("名稱 = \"值\"\nprint(名稱)\n");
        je::DocumentMirror mirror(&document);
        je::SyntaxTree tree(&mirror, je::grammarFor("python"));
        QCOMPARE(styleOf(tree, "print"), je::TokenStyle::FunctionBuiltin);
        QCOMPARE(styleOf(tree, "\"值\""), je::TokenStyle::String);
    }
};

QTEST_MAIN(TestSyntax)
#include "test_syntax.moc"
