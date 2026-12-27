// 從測試視窗接手一個失敗的測試：用真的 pytest、unittest 與 debugpy，停在失敗的那一行。
// Taking over a failed test from the Tests window: real pytest, unittest and debugpy, stopping at the line that failed.
#include "core/RunConfig.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/DebugSession.h"
#include "ui/MainWindow.h"
#include "ui/TestsPanel.h"

#include "RestoreWorkingDirectory.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 30000;

const char* const kTests =
    "import unittest\n\n\n"
    "def check(value):\n    if value > 1:\n        raise ValueError('too big')\n\n\n"
    "class TestChecks(unittest.TestCase):\n"
    "    def test_helper(self):\n        for value in range(5):\n            check(value)\n\n"
    "    def test_assertion(self):\n        left = 3\n        self.assertEqual(left, 4)\n\n"
    "    def test_ok(self):\n        self.assertTrue(True)\n";

}  // namespace

class TestDebugFailures : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        python_ = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python_, {"-c", "import pytest, debugpy"});
        if (python_.isEmpty() || !probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest and debugpy are not installed for the test interpreter");
        }
        je::openSettings()->setValue(je::settings_keys::kInterpreter, python_);
    }

    void failedTestsAreDebuggedWhereTheyFail_data() {
        QTest::addColumn<QString>("runner");
        QTest::addColumn<QString>("test");
        QTest::addColumn<int>("line");
        QTest::addColumn<bool>("anyCode");
        QTest::newRow("pytest, in a helper") << "pytest" << "test_helper" << 5 << false;
        QTest::newRow("pytest, an assertion") << "pytest" << "test_assertion" << 15 << false;
        // 使用者關掉「只停在自己的程式碼」也一樣 / The same with "stop only in my code" turned off.
        QTest::newRow("pytest, any code") << "pytest" << "test_helper" << 5 << true;
        QTest::newRow("unittest") << "unittest" << "test_helper" << 5 << false;
    }

    void failedTestsAreDebuggedWhereTheyFail() {
        QFETCH(QString, runner);
        QFETCH(QString, test);
        QFETCH(int, line);
        QFETCH(bool, anyCode);
        je::openSettings()->setValue(je::settings_keys::kDefaultTestRunner, runner);
        je::openSettings()->setValue(je::settings_keys::kDebugJustMyCode, !anyCode);
        QTemporaryDir dir;
        const QString root = QDir::cleanPath(QFileInfo(dir.path()).canonicalFilePath());
        QVERIFY(QDir(root).mkpath("tests"));
        const QString path = root + "/tests/test_checks.py";
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(kTests);
        file.close();
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.startWith(root);
        auto* editor = window.openFile(path);
        QTRY_VERIFY(editor != nullptr && !editor->isLoading());
        auto* tests = window.findChild<je::TestsPanel*>();
        QSignalSpy ended(tests, &je::TestsPanel::sessionEnded);
        for (auto* action : window.findChildren<QAction*>()) {
            if (action->text() == "Run Tests in Current File") {
                action->trigger();
            }
        }
        QTRY_COMPARE_WITH_TIMEOUT(ended.size(), 1, kTimeoutMs);
        QCOMPARE(ended.first().at(2).toInt(), 2);

        auto* tree = tests->findChild<QTreeWidget*>();
        auto* debug = tests->findChild<QToolButton*>("debugTest");
        tree->topLevelItem(0)->setSelected(true);
        QVERIFY(!debug->isEnabled());
        tree->clearSelection();
        tree->findItems(test, Qt::MatchContains | Qt::MatchRecursive).first()->setSelected(true);
        QVERIFY(debug->isEnabled());
        auto* session = window.findChild<je::DebugSession*>();
        QSignalSpy reached(session, &je::DebugSession::locationReached);
        auto* send = tests->findChild<QToolButton*>("sendFailures");
        QVERIFY(send->isEnabled());
        send->click();
        QString sent = copyInstead(window);
        QVERIFY2(sent.contains("test_helper") && sent.contains("test_assertion") && sent.contains("too big"), qPrintable(sent));
        QVERIFY(!sent.contains("test_ok"));
        debug->click();
        QTRY_VERIFY_WITH_TIMEOUT(!reached.isEmpty() || !session->isActive(), kTimeoutMs);
        QVERIFY(!reached.isEmpty());
        QCOMPARE(QFileInfo(reached.first().at(0).toString()).fileName(), QString("test_checks.py"));
        QCOMPARE(reached.first().at(1).toInt(), line);
        QApplication::clipboard()->clear();
        auto* state = window.findChild<QAction*>("sendDebugState");
        QTRY_VERIFY(state->isEnabled());
        state->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QMenu*>("agentTargets") != nullptr, kTimeoutMs);
        sent = copyInstead(window);
        QVERIFY2(sent.contains("Call stack") && sent.contains(QStringLiteral("test_checks.py:%1").arg(line + 1)), qPrintable(sent));
        QVERIFY2(sent.contains(test == "test_helper" ? "value = 2" : "left = 3"), qPrintable(sent));
        session->stop();
        QTRY_VERIFY_WITH_TIMEOUT(!session->isActive(), kTimeoutMs);
    }

private:
    // 這裡沒有代理，所以選單會問要怎麼辦；選複製 / No agent runs here, so a menu asks what to do, and the answer is to copy.
    static QString copyInstead(je::MainWindow& window) {
        auto* menu = window.findChild<QMenu*>("agentTargets");
        if (menu == nullptr) {
            return {};
        }
        QApplication::clipboard()->clear();
        menu->findChild<QAction*>("copyForAgent")->trigger();
        delete menu;
        return QApplication::clipboard()->text();
    }

    QString python_;
};

QTEST_MAIN(TestDebugFailures)
#include "test_debug_failures.moc"
