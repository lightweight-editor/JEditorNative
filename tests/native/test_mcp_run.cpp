// AI 用戶端執行專案的程式碼：真的跑 pytest 與 debugpy，並和使用者看到同一個測試視窗。
// AI clients running the project's code: real pytest and debugpy, in the same windows the user sees.
#include "core/Settings.h"
#include "core/WorktreeOverview.h"
#include "ui/CodeEditor.h"
#include "ui/DebugSession.h"
#include "ui/MainWindow.h"
#include "ui/SharedDebug.h"
#include "ui/TestsPanel.h"

#include "McpClient.h"
#include "RestoreWorkingDirectory.h"

#include <QApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>

#include <memory>

using mcp_fixture::allow;
using mcp_fixture::Client;
using mcp_fixture::writeFile;

namespace {

constexpr int kProbeTimeoutMs = 30000;
// 很多測試同時跑時，偵錯器要很久才啟動 / With many tests at once the debugger takes long to start.
constexpr int kWaitSeconds = 45;

const char* const kTests =
    "import time\n\n\n"
    "def test_ok():\n    assert True\n\n\n"
    "def test_bad():\n    left = 1\n    assert left == 2\n\n\n"
    "def test_slow():\n    time.sleep(60)\n";

const char* const kProgram =
    "import sys\n\n\n"
    "def share(total, people):\n    return total / people\n\n\n"
    "def main():\n    people = [3, 0, 2]\n    for count in people:\n        print('share', share(6, count))\n\n\n"
    "print('arguments', sys.argv[1:])\nmain()\n";

}  // namespace

class TestMcpRun : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        python_ = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python_, {"-c", "import pytest, debugpy"});
        if (python_.isEmpty() || !probe.waitForFinished(kProbeTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest and debugpy are not installed for the test interpreter");
        }
        je::openSettings()->setValue(je::settings_keys::kInterpreter, python_);
    }

    void testsRunAndTheirResultsAreReadLater() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        // macOS 的暫存資料夾經過符號連結 / The temporary folder of macOS is behind a symbolic link.
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        writeFile(root + "/pytest.ini", "[pytest]\n");
        writeFile(root + "/tests/test_sample.py", kTests);
        const QDateTime began = QDateTime::currentDateTimeUtc();
        je::MainWindow window;
        window.startWith(root);
        Client client(root);
        QVERIFY(client.call("run_tests", {{"target", "tests"}}).contains("needs the \"run\" permission"));
        allow(window, "Read, Run Tests and Debug");
        QVERIFY(client.call("get_test_results").contains("There is no such run"));
        QVERIFY(client.call("run_tests", {{"target", "../outside.py"}}).contains("outside the project"));
        QVERIFY(client.call("run_tests", {{"configuration", "Missing"}}).contains("The user has saved none"));

        const QString file = root + "/tests/test_sample.py";
        auto* editor = window.openFile(file);
        QTRY_VERIFY(editor != nullptr && !editor->isLoading());
        editor->appendPlainText("# not saved");
        const QString started = client.call("run_tests", {{"target", "tests/test_sample.py::test_bad"}});
        QVERIFY2(started.startsWith("Started run ") && started.contains("tests/test_sample.py"), qPrintable(started));
        // 不替使用者存檔 / The user's file is not saved for them.
        QVERIFY(editor->document()->isModified());
        editor->document()->setModified(false);
        const QString failed = client.call("get_test_results", {{"wait_seconds", kWaitSeconds}});
        QVERIFY2(failed.contains("0 passed, 1 failed") && failed.contains("FAILED tests/test_sample.py::test_bad\nat tests/test_sample.py:10")
                     && failed.contains("assert 1 == 2"), qPrintable(failed));
        // 使用者看到的是同一次測試 / The user sees the same run.
        QCOMPARE(window.findChild<je::TestsPanel*>()->session(0)->cases.size(), 1);
        // 結果也記在檢查點旁邊，工作樹總覽從那裡讀 / The result is kept beside the checkpoints too, where the worktree overview reads it.
        // 只讀檔案：同時由兩邊建立這個專案的檢查點倉庫會互相搶鎖 / Only read the file: creating the project's checkpoint repository from
        // here as well would compete for its lock.
        const auto recorded = [&began]() -> std::optional<je::TestRecord> {
            QDirIterator files(QDir(je::configDirectory()).filePath("checkpoints"), {"tests.json"}, QDir::Files, QDirIterator::Subdirectories);
            while (files.hasNext()) {
                je::CheckpointStore store;
                store.folder = files.nextFileInfo().absolutePath();
                const auto record = je::readTestRecord(store);
                if (record && record->began >= began) {
                    return record;
                }
            }
            return std::nullopt;
        };
        QTRY_VERIFY_WITH_TIMEOUT(recorded().has_value(), kProbeTimeoutMs);
        QCOMPARE(recorded()->failed, 1);
        QCOMPARE(recorded()->passed, 0);

        client.call("run_tests", {{"target", "tests/test_sample.py::test_slow"}});
        const auto slow = window.findChild<je::TestsPanel*>()->session(0);
        QVERIFY(slow && slow->id > 1);
        QVERIFY(client.call("get_test_results", {{"run_id", slow->id}, {"wait_seconds", 1}}).contains("still"));
        client.call("stop_tests", {{"run_id", slow->id}});
        const QString stopped = client.call("get_test_results", {{"run_id", slow->id}, {"wait_seconds", kWaitSeconds}});
        QVERIFY2(stopped.contains("finished. Stopped"), qPrintable(stopped));
        QCOMPARE(recorded()->failed, 1);
        // 沒有結果時附上輸出 / The output comes along when there are no results.
        client.call("run_tests", {{"target", "tests/test_sample.py::test_missing"}});
        const QString missing = client.call("get_test_results", {{"wait_seconds", kWaitSeconds}});
        QVERIFY2(missing.contains("The end of the output:") && missing.contains("test_missing"), qPrintable(missing));
    }

    void clientAndUserShareOneDebugSession() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        const QString root = QDir::cleanPath(dir.path());
        const QString file = root + "/program.py";
        writeFile(file, kProgram);
        je::MainWindow window;
        window.show();
        window.startWith(root);
        auto* session = window.findChild<je::DebugSession*>();
        auto* shared = window.findChild<je::SharedDebug*>();
        auto* takeOver = window.findChild<QToolButton*>("TakeOverDebugger");
        auto* handOver = window.findChild<QWidget*>("SharedDebugBar")->findChild<QPushButton*>();
        Client client(root);
        QVERIFY(client.call("start_debugging", {{"target", "program.py"}}).contains("needs the \"run\" permission"));
        allow(window, "Read, Run Tests and Debug");
        QVERIFY(client.call("debug_control", {{"action", "continue"}}).contains("There is no debug session"));

        // 條件中斷點，再跑到錯誤 / A conditional breakpoint first, then on to the error.
        QVERIFY(client.call("set_breakpoint", {{"path", "program.py"}, {"line", 11}, {"condition", "count == 3"}}).contains("program.py:11  if count == 3"));
        const QString first = client.call("start_debugging", {{"target", "program.py"}, {"parameters", "one 'two words'"}, {"wait_seconds", kWaitSeconds}});
        QVERIFY2(first.contains("The program is stopped: breakpoint") && first.contains("* 0 main  program.py:11") && first.contains("people = [3, 0, 2]")
                     && first.contains("arguments"), qPrintable(first));
        QVERIFY(shared->clientControls() && takeOver->isVisible());
        // 不替使用者開檔 / No file is opened on the user's screen.
        QVERIFY(window.findChildren<je::CodeEditor*>().isEmpty());
        const QString error = client.call("debug_control", {{"action", "continue"}, {"wait_seconds", kWaitSeconds}});
        QVERIFY2(error.contains("ZeroDivisionError") && error.contains("program.py:5") && error.contains("people = 0"), qPrintable(error));
        QCOMPARE(client.call("evaluate", {{"expression", "total + 1"}}), QString("7"));
        // 別層的變數，不改變使用者看的那一層 / Another frame's variables, without moving the user's frame.
        const int selected = session->currentFrame();
        QCOMPARE(client.call("evaluate", {{"expression", "count"}, {"frame", 1}}), QString("0"));
        QVERIFY(client.call("get_debug_state", {{"frame", 1}}).contains("count = 0"));
        QCOMPARE(session->currentFrame(), selected);

        // 使用者接手：停下來的地方打開，代理只能看 / The user takes over: the place opens, and the client can only look.
        takeOver->click();
        QVERIFY(!shared->clientControls() && !takeOver->isVisible());
        QTRY_COMPARE(window.findChildren<je::CodeEditor*>().size(), 1);
        QCOMPARE(handOver->text(), QString("Hand Back"));
        QVERIFY(client.call("debug_control", {{"action", "continue"}}).contains("The user has taken over"));
        QVERIFY(client.failed);
        QVERIFY(client.call("evaluate", {{"expression", "1"}}).contains("The user has taken over"));
        QVERIFY(client.call("remove_breakpoint", {{"path", "program.py"}, {"line", 11}}).contains("The user has taken over"));
        const QString looked = client.call("get_debug_state");
        QVERIFY2(looked.contains("people = 0") && looked.contains("The user has taken over"), qPrintable(looked));

        // 交還：等著的查詢馬上回答，代理繼續 / Handing back answers the waiting question at once, and the client goes on.
        QTimer::singleShot(500, handOver, &QPushButton::click);
        QElapsedTimer waited;
        waited.start();
        const QString back = client.call("get_debug_state", {{"wait_seconds", kWaitSeconds}});
        QVERIFY2(back.contains("ZeroDivisionError") && !back.contains("taken over"), qPrintable(back));
        QVERIFY(waited.elapsed() < 10000 && shared->clientControls());
        const QString ended = client.call("debug_control", {{"action", "continue"}, {"wait_seconds", kWaitSeconds}});
        QVERIFY2(ended.contains("The program has ended."), qPrintable(ended));
        QVERIFY(!session->isActive() && !shared->clientControls());
        QVERIFY(client.call("remove_breakpoint", {{"path", "program.py"}, {"line", 11}}).contains("There are no breakpoints"));
    }

    void failingTestsStopWhereTheyFail() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        const QString root = QDir::cleanPath(dir.path());
        writeFile(root + "/pytest.ini", "[pytest]\n");
        writeFile(root + "/tests/test_sample.py", kTests);
        je::MainWindow window;
        window.show();
        window.startWith(root);
        allow(window, "Read, Run Tests and Debug");
        auto* session = window.findChild<je::DebugSession*>();
        auto client = std::make_unique<Client>(root);
        const QString failed = client->call("start_debugging", {{"target", "tests/test_sample.py::test_bad"}, {"wait_seconds", kWaitSeconds}});
        QVERIFY2(failed.contains("AssertionError") && failed.contains("tests/test_sample.py:10") && failed.contains("left = 1"), qPrintable(failed));

        // 使用者自己按「繼續」也算接手 / The user pressing Resume counts as taking over.
        for (auto* action : window.findChildren<QAction*>()) {
            if (action->text() == "Resume Program") {
                action->trigger();
            }
        }
        QVERIFY(!window.findChild<je::SharedDebug*>()->clientControls());
        QTRY_VERIFY_WITH_TIMEOUT(!session->isActive(), 20000);

        // 用戶端離開後，工作階段回到使用者手上 / When the client leaves, the session is the user's.
        client->call("start_debugging", {{"target", "tests/test_sample.py::test_bad"}, {"wait_seconds", kWaitSeconds}});
        QVERIFY(window.findChild<je::SharedDebug*>()->clientControls() && session->isPaused());
        client.reset();
        QTRY_VERIFY(!window.findChild<je::SharedDebug*>()->clientControls());
        QVERIFY(session->isPaused());
        session->stop();
        QTRY_VERIFY_WITH_TIMEOUT(!session->isActive(), 20000);
        // 啟動不了時把原因交給用戶端，不跳出對話框 / A start that fails gives the client the reason and opens no dialog.
        je::openSettings()->setValue(je::settings_keys::kInterpreter, root + "/missing/python.exe");
        client = std::make_unique<Client>(root);
        const QString missing = client->call("start_debugging", {{"target", "tests/test_sample.py::test_bad"}, {"wait_seconds", kWaitSeconds}});
        je::openSettings()->setValue(je::settings_keys::kInterpreter, python_);
        QVERIFY(QApplication::activeModalWidget() == nullptr);
        QVERIFY2(missing.contains("could not start"), qPrintable(missing));
    }

private:
    QString python_;
};

QTEST_MAIN(TestMcpRun)
#include "test_mcp_run.moc"
