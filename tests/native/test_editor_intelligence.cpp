#include "core/LspFeatures.h"
#include "syntax/DocumentMirror.h"
#include "syntax/SyntaxOutline.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/FoldingController.h"
#include "ui/MultiCursor.h"
#include "ui/SignatureHelpPopup.h"
#include "ui/StructurePanel.h"

#include <QAbstractItemModelTester>
#include <QTreeView>

#include <QTextBlock>
#include <QTextDocument>
#include <QtTest>

namespace {

const char* const kPython =
    "class Shape:\n"            // 0
    "    def area(self):\n"     // 1
    "        if self.big:\n"    // 2
    "            return 2\n"    // 3
    "        else:\n"           // 4
    "            return 1\n"    // 5
    "\n"                        // 6
    "def helper(\n"             // 7
    "    a,\n"                  // 8
    "):\n"                      // 9
    "    \"\"\"Doc\n"           // 10
    "    more.\"\"\"\n"         // 11
    "    return a\n";           // 12

void placeCursor(je::CodeEditor& editor, int position) {
    QTextCursor cursor = editor.textCursor();
    cursor.setPosition(position);
    editor.setTextCursor(cursor);
}

}  // namespace

class TestEditorIntelligence : public QObject {
    Q_OBJECT

private slots:
    void structureFollowsCaretAndActivatesOnlyLiveSymbols() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText(kPython);
        je::StructurePanel panel;
        panel.setEditor(&editor, nullptr);
        panel.show();
        auto* tree = panel.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* model = tree->model();
        QAbstractItemModelTester tester(model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QTRY_COMPARE(model->rowCount(), 2);
        const auto shape = model->index(0, 0);
        const auto method = model->index(0, 0, shape);
        QCOMPARE(shape.data().toString(), QStringLiteral("Shape"));
        QCOMPARE(model->rowCount(shape), 1);
        QCOMPARE(method.parent(), shape);
        QCOMPARE(method.data().toString(), QStringLiteral("area"));
        QVERIFY(tree->isExpanded(shape));
        emit tree->activated(method);
        QCOMPARE(editor.textCursor().blockNumber(), 1);
        QCOMPARE(editor.textCursor().positionInBlock(), 8);
        editor.goTo({9, 0});
        QCOMPARE(tree->currentIndex(), model->index(1, 0));
        tree->collapse(shape);
        editor.goTo({4, 0});
        QCOMPARE(tree->currentIndex(), method);
        QVERIFY(tree->isExpanded(shape));
        editor.setPlainText("def replacement():\n    pass\n");
        emit tree->clicked(method);
        QCOMPARE(editor.textCursor().blockNumber(), 0);
        QTRY_COMPARE(model->rowCount(), 1);
        QCOMPARE(model->index(0, 0).data().toString(), QStringLiteral("replacement"));
    }

    void hiddenAndSwitchedStructureNeverPublishesAStaleOutline() {
        je::CodeEditor large;
        large.setLanguage("python");
        large.setPlainText(QStringLiteral("def first():\n    pass\n").repeated(12000));
        je::CodeEditor latest;
        latest.setLanguage("python");
        latest.setPlainText("class 最新:\n    pass\n");
        je::StructurePanel panel;
        panel.setEditor(&large, nullptr);
        panel.show();
        auto* view = panel.findChild<QTreeView*>();
        auto* model = view->model();
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 12000, 10000);
        large.goTo({23999, 0});
        QCOMPARE(view->currentIndex().row(), 11999);
        panel.hide();
        QCOMPARE(model->rowCount(), 0);
        panel.show();
        panel.setEditor(&latest, nullptr);
        QTRY_COMPARE(model->rowCount(), 1);
        QCOMPARE(model->index(0, 0).data().toString(), QStringLiteral("最新"));
        panel.setEditor(nullptr, nullptr);
        QCOMPARE(model->rowCount(), 0);
    }

    void pythonFoldsComeFromTheSyntaxTree() {
        QTextDocument document;
        je::DocumentMirror mirror(&document);
        document.setPlainText(kPython);
        je::SyntaxTree tree(&mirror, je::grammarFor("python"));
        const QList<je::FoldRange> ranges = je::syntaxFoldRanges(tree.tree());
        // 類別、方法、if（到 else 之前）、else、函式、參數列與多行字串
        // Class, method, if (up to its else), else, function, parameters and a multi-line string.
        QVERIFY(ranges.contains(je::FoldRange{0, 5}));
        QVERIFY(ranges.contains(je::FoldRange{1, 5}));
        QVERIFY(ranges.contains(je::FoldRange{2, 3}));
        QVERIFY(ranges.contains(je::FoldRange{4, 5}));
        QVERIFY(ranges.contains(je::FoldRange{7, 12}));
        QVERIFY(ranges.contains(je::FoldRange{10, 11}));
    }

    void pythonSymbolsComeFromTheSyntaxTree() {
        QTextDocument document;
        je::DocumentMirror mirror(&document);
        document.setPlainText(kPython);
        je::SyntaxTree tree(&mirror, je::grammarFor("python"));
        const QList<je::SymbolEntry> symbols = je::syntaxSymbols(tree.tree(), mirror.text());
        QCOMPARE(symbols.size(), 3);
        QCOMPARE(symbols[0].name, QString("Shape"));
        QCOMPARE(symbols[1].name, QString("area"));
        QCOMPARE(symbols[1].depth, 1);
        QCOMPARE(symbols[1].kind, 6);
        QCOMPARE(symbols[2].name, QString("helper"));
        QCOMPARE(symbols[2].kind, 12);
    }

    void foldingHidesTheBodyAndTheCaretUnfoldsIt() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText(kPython);
        je::FoldingController* folding = editor.folding();
        folding->updateNow();
        QVERIFY(folding->isFoldStart(1));
        folding->fold(1);
        QVERIFY(folding->isFolded(1));
        QVERIFY(!editor.document()->findBlockByNumber(3).isVisible());
        QVERIFY(editor.document()->findBlockByNumber(7).isVisible());
        // 游標移進收起的範圍就展開 / Moving the caret into the folded region opens it.
        placeCursor(editor, editor.document()->findBlockByNumber(3).position());
        QVERIFY(!folding->isFolded(1));
        QVERIFY(editor.document()->findBlockByNumber(3).isVisible());
        folding->foldAll();
        QVERIFY(!editor.document()->findBlockByNumber(8).isVisible());
        folding->unfoldAll();
        QVERIFY(editor.document()->findBlockByNumber(8).isVisible());
    }

    void foldsFollowEditsAbove() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText(kPython);
        editor.folding()->updateNow();
        editor.folding()->fold(7);
        QTextCursor cursor(editor.document());
        cursor.insertText("import os\n");
        QVERIFY(editor.folding()->isFolded(8));
        editor.folding()->updateNow();
        QVERIFY(editor.folding()->isFolded(8));
        QVERIFY(!editor.document()->findBlockByNumber(10).isVisible());
    }

    void indentationFoldingWorksWithoutAGrammar() {
        je::CodeEditor editor;
        editor.setLanguage("yaml");
        editor.setPlainText("root:\n  child: 1\n  other: 2\nnext: 3\n");
        editor.folding()->updateNow();
        QCOMPARE(editor.folding()->ranges(), (QList<je::FoldRange>{{0, 2}}));
    }

    void extraCaretsTypeAndDeleteTogether() {
        je::CodeEditor editor;
        editor.setPlainText("name = 1\nname = 2\nname = 3\n");
        placeCursor(editor, 0);
        je::MultiCursor* carets = editor.multiCursor();
        carets->addNextOccurrence();
        QCOMPARE(editor.textCursor().selectedText(), QString("name"));
        carets->addNextOccurrence();
        carets->addNextOccurrence();
        QCOMPARE(carets->extraCursors().size(), 2);
        QTest::keyClicks(&editor, "id");
        QCOMPARE(editor.toPlainText(), QString("id = 1\nid = 2\nid = 3\n"));
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(editor.toPlainText(), QString("i = 1\ni = 2\ni = 3\n"));
        // 一次復原回到打字之前 / One undo takes it back to before the typing.
        editor.undo();
        QCOMPARE(editor.toPlainText(), QString("id = 1\nid = 2\nid = 3\n"));
        QTest::keyClick(&editor, Qt::Key_Escape);
        QVERIFY(!carets->isActive());
    }

    void selectAllOccurrencesAndAltShiftClick() {
        je::CodeEditor editor;
        editor.setPlainText("a b a b a\n");
        placeCursor(editor, 0);
        editor.multiCursor()->selectAllOccurrences();
        QCOMPARE(editor.multiCursor()->extraCursors().size(), 2);
        QTest::keyClick(&editor, Qt::Key_End);
        QTest::keyClicks(&editor, ";");
        QCOMPARE(editor.toPlainText(), QString("a b a b a;\n"));
        editor.multiCursor()->clear();
        editor.multiCursor()->toggleCaretAt(2);
        editor.multiCursor()->toggleCaretAt(2);
        QVERIFY(!editor.multiCursor()->isActive());
    }

    void theActiveParameterIsBold() {
        je::SignatureInfo signature;
        signature.label = "f(a, b<c>)";
        signature.parameters = {{2, 3}, {5, 9}};
        signature.activeParameter = 1;
        QCOMPARE(je::SignatureHelpPopup::formatSignature(signature), QString("f(a, <b>b&lt;c&gt;</b>)"));
        signature.activeParameter = 5;
        QCOMPARE(je::SignatureHelpPopup::formatSignature(signature), QString("f(a, b&lt;c&gt;)"));
    }
};

QTEST_MAIN(TestEditorIntelligence)
#include "test_editor_intelligence.moc"
