// AI 用戶端執行專案的程式碼：真的跑 pytest 與 debugpy，並和使用者看到同一個測試視窗。
// AI clients running the project's code: real pytest and debugpy, in the same windows the user sees.
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/TestsPanel.h"

#include "McpClient.h"

#include <QSettings>
#include <QTemporaryDir>

using mcp_fixture::allow;
using mcp_fixture::Client;
using mcp_fixture::writeFile;

namespace {

constexpr int kProbeTimeoutMs = 30000;

const char* const kTests =
    "import time\n\n\n"
    "def test_ok():\n    assert True\n\n\n"
    "def test_bad():\n    left = 1\n    assert left == 2\n\n\n"
    "def test_slow():\n    time.sleep(60)\n";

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
        const QString root = QDir::cleanPath(dir.path());
        writeFile(root + "/pytest.ini", "[pytest]\n");
        writeFile(root + "/tests/test_sample.py", kTests);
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
        const QString failed = client.call("get_test_results", {{"wait_seconds", 15}});
        QVERIFY2(failed.contains("0 passed, 1 failed") && failed.contains("FAILED tests/test_sample.py::test_bad\nat tests/test_sample.py:10")
                     && failed.contains("assert 1 == 2"), qPrintable(failed));
        // 使用者看到的是同一次測試 / The user sees the same run.
        QCOMPARE(window.findChild<je::TestsPanel*>()->session(0)->cases.size(), 1);

        client.call("run_tests", {{"target", "tests/test_sample.py::test_slow"}});
        const auto slow = window.findChild<je::TestsPanel*>()->session(0);
        QVERIFY(slow && slow->id > 1);
        QVERIFY(client.call("get_test_results", {{"run_id", slow->id}, {"wait_seconds", 1}}).contains("still"));
        client.call("stop_tests", {{"run_id", slow->id}});
        const QString stopped = client.call("get_test_results", {{"run_id", slow->id}, {"wait_seconds", 15}});
        QVERIFY2(stopped.contains("finished. Stopped"), qPrintable(stopped));
        // 沒有結果時附上輸出 / The output comes along when there are no results.
        client.call("run_tests", {{"target", "tests/test_sample.py::test_missing"}});
        const QString missing = client.call("get_test_results", {{"wait_seconds", 15}});
        QVERIFY2(missing.contains("The end of the output:") && missing.contains("test_missing"), qPrintable(missing));
    }

private:
    QString python_;
};

QTEST_MAIN(TestMcpRun)
#include "test_mcp_run.moc"
