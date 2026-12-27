#include "core/BreakpointStore.h"
#include "ui/DebugPanel.h"
#include "ui/SharedDebug.h"

#include <QAction>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTextBlock>
#include <QTreeWidget>
#include <QtTest>

class TestDebugPanel : public QObject {
    Q_OBJECT

private slots:
    void orderedDebugNeedsALocalMatchingPytestLaunch() {
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        QSignalSpy ended(&session, &je::DebugSession::finished);
        je::DebugLaunch launch;
        launch.module = "pytest";
        launch.orderedCases = {"a.py::test_one", "a.py::test_two"};
        launch.arguments = {"a.py::test_two", "a.py::test_one"};
        QVERIFY(session.start(launch));
        QCOMPARE(ended.count(), 1);
        QVERIFY(ended.last().first().toBool());
        QVERIFY(!session.isActive());
        launch.arguments = launch.orderedCases;
        launch.attachPort = 5678;
        QVERIFY(session.start(launch));
        QCOMPARE(ended.count(), 2);
        QVERIFY(ended.last().first().toBool());
        QVERIFY(!session.isActive());
        launch.attachPort = 0;
        launch.targetCase = 2;
        QVERIFY(session.start(launch));
        QCOMPARE(ended.count(), 3);
        QVERIFY(ended.last().first().toBool());
        QVERIFY(!session.isActive());
    }

    void cancellingSequencePreparationCannotStartALateSession() {
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        QSignalSpy ended(&session, &je::DebugSession::finished);
        je::DebugLaunch launch;
        launch.module = "pytest";
        launch.orderedCases = {"a.py::test_one"};
        launch.arguments = launch.orderedCases;
        QVERIFY(session.start(launch));
        QCOMPARE(session.state(), je::DebugSession::State::Starting);
        session.stop();
        QCOMPARE(ended.count(), 1);
        QVERIFY(!ended.first().first().toBool());
        QVERIFY(!session.isDebuggingSequence());
        QTRY_VERIFY(session.findChildren<QFutureWatcherBase*>().isEmpty());
        QCOMPARE(ended.count(), 1);
        QVERIFY(!session.isActive());
    }

    void expectationsCompareOnlyLoadedValues() {
        je::DebugExpectation expected{"value", "int", "42", "=="};
        QCOMPARE(expected.comparison({}), je::SharedDebug::tr("Not loaded"));
        QCOMPARE(expected.comparison({"value", "42", "str"}), je::SharedDebug::tr("Different type"));
        QCOMPARE(expected.comparison({"value", "42...", "int"}), je::SharedDebug::tr("Truncated"));
        QCOMPARE(expected.comparison({"value", "43", "int"}), je::SharedDebug::tr("Different value"));
        expected.operation = "!=";
        QCOMPARE(expected.comparison({"value", "43", "int"}), je::SharedDebug::tr("Matches"));
    }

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

    void longCompletedLinesAndOpenLinesKeepTheirTails() {
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        auto* console = panel.findChild<QPlainTextEdit*>();
        constexpr int kLineLimit = 16 * 1024;
        const auto span = QString::fromUcs4(U"🟦").repeated(2047);
        for (int i = 0; i < 4; ++i) {
            session.output(span, "stdout");
        }
        session.output("final-characters\r\n" + span.repeated(20) + "end", "stderr");
        const auto lines = console->toPlainText().split(u'\n');
        QCOMPARE(lines.size(), 2);
        QVERIFY(lines.first().endsWith("final-characters"));
        QVERIFY(lines.last().endsWith("end"));
        for (const auto& line : lines) {
            QVERIFY(line.size() <= kLineLimit);
            QCOMPARE(QString::fromUtf8(line.toUtf8()), line);
        }
        panel.clearConsole();
        session.output("fresh", "stdout");
        QCOMPARE(console->toPlainText(), "fresh");
    }

    void multilineOutputBoundsBothTextAndBlockCount() {
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        auto* console = panel.findChild<QPlainTextEdit*>();
        const auto lines = (QString(256, u'x') + u'\n').repeated(16);
        for (int i = 0; i < 256; ++i) {
            session.output(lines, "stdout");
        }
        constexpr int kHistoryLimit = 512 * 1024;
        QVERIFY(console->document()->characterCount() <= kHistoryLimit);
        session.output(QStringLiteral("log\n").repeated(25000) + "last", "stdout");
        QVERIFY(console->blockCount() <= je::DebugPanel::kMaxConsoleLines);
        QCOMPARE(console->document()->lastBlock().text(), "last");
    }
};

QTEST_MAIN(TestDebugPanel)
#include "test_debug_panel.moc"
