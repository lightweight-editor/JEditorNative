#include "core/BreakpointStore.h"
#include "ui/DebugPanel.h"

#include <QAction>
#include <QInputDialog>
#include <QLineEdit>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTreeWidget>
#include <QtTest>

class TestDebugPanel : public QObject {
    Q_OBJECT

private slots:
    void variableKeysLeaveGlobalShortcutsAloneOutsideTheTree() {
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        auto* tabs = panel.findChild<QTabWidget*>();
        auto* tree = tabs->currentWidget()->findChild<QTreeWidget*>();
        QVERIFY(tree);
        auto* next = panel.addAction("Next error", QKeySequence(Qt::Key_F2));
        auto* window = panel.addAction("New window", QKeySequence(Qt::SHIFT | Qt::Key_F4));
        QSignalSpy errors(next, &QAction::triggered);
        QSignalSpy windows(window, &QAction::triggered);
        panel.show();
        tree->setFocus();
        QTRY_VERIFY(tree->hasFocus());
        QTest::keyClick(tree, Qt::Key_F2);
        QTest::keyClick(tree, Qt::Key_F4, Qt::ShiftModifier);
        QCOMPARE(errors.size(), 0);
        QCOMPARE(windows.size(), 0);
        QVERIFY(!panel.findChild<QInputDialog*>());

        panel.focusConsole({});
        auto* prompt = tabs->currentWidget()->findChild<QLineEdit*>();
        QVERIFY(prompt && prompt->hasFocus());
        QTest::keyClick(prompt, Qt::Key_F2);
        QTest::keyClick(prompt, Qt::Key_F4, Qt::ShiftModifier);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(windows.size(), 1);
    }

    void insertOpensTheWatchPromptFromEitherTree() {
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        auto* tabs = panel.findChild<QTabWidget*>();
        auto* variables = tabs->currentWidget()->findChild<QTreeWidget*>();
        auto* conflict = panel.addAction("Elsewhere", QKeySequence(Qt::Key_Insert));
        QSignalSpy global(conflict, &QAction::triggered);
        panel.show();
        variables->setFocus();
        QTRY_VERIFY(variables->hasFocus());
        QTest::keyClick(variables, Qt::Key_Insert);
        QCOMPARE(global.size(), 0);
        auto* prompt = tabs->currentWidget()->findChild<QLineEdit*>();
        auto* watches = tabs->currentWidget()->findChild<QTreeWidget*>();
        QVERIFY(watches && watches != variables && prompt && prompt->hasFocus());
        prompt->setText("item.count");
        QTest::keyClick(prompt, Qt::Key_Return);
        QCOMPARE(watches->topLevelItemCount(), 1);
        QCOMPARE(watches->topLevelItem(0)->text(0), "item.count");
        watches->setFocus();
        QTest::keyClick(watches, Qt::Key_Insert);
        QCOMPARE(global.size(), 0);
        QVERIFY(prompt->hasFocus());
    }
};

QTEST_MAIN(TestDebugPanel)
#include "test_debug_panel.moc"
