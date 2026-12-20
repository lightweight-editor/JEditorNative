#include "core/ConsoleInput.h"
#include "core/ProcessList.h"

#include <QtTest>

#include <algorithm>

class TestConsoleInput : public QObject {
    Q_OBJECT

private slots:
    void aSingleLineIsSentAsIs() {
        QCOMPARE(je::prepareConsoleInput("x = 1"), QString("x = 1\r"));
        QCOMPARE(je::prepareConsoleInput("   \n"), QString());
    }

    void blocksAreClosedAndBlankLinesDropped() {
        const QString code = "    def f():\n        a = 1\n\n        return a\n    print(f())\n";
        QCOMPARE(je::prepareConsoleInput(code), QString("def f():\r    a = 1\r    return a\r\rprint(f())\r"));
    }

    void continuationClausesStayInTheBlock() {
        const QString code = "if x:\n    y()\nelse:\n    z()";
        QCOMPARE(je::prepareConsoleInput(code), QString("if x:\r    y()\relse:\r    z()\r\r"));
    }

    void debugpyListenAddressesAreFound() {
        QCOMPARE(je::debugpyListenAddress("python -m debugpy --listen 5678 app.py"),
                 std::optional<je::ListenAddress>({"127.0.0.1", 5678}));
        QCOMPARE(je::debugpyListenAddress("\"C:\\Py\\python.exe\" -m debugpy --listen 0.0.0.0:6000 --wait-for-client x.py"),
                 std::optional<je::ListenAddress>({"127.0.0.1", 6000}));
        QCOMPARE(je::debugpyListenAddress("python -m debugpy --listen host.local:7000 y.py")->host, QString("host.local"));
        QVERIFY(!je::debugpyListenAddress("python app.py --listen 5678").has_value());
        QVERIFY(!je::debugpyListenAddress("python -m debugpy --connect 5678").has_value());
    }

    void processesCanBeListed() {
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
        // 至少找得到測試自己（名稱以 test_ 開頭）/ At least this test itself is found (its name starts with test_).
        const QList<je::ProcessInfo> processes = je::listProcesses("test_console");
        QVERIFY(!processes.isEmpty());
        // 並行執行時 test_console_variables 也符合前綴，所以不能假設第一筆就是自己
        // Run in parallel, test_console_variables matches the prefix too, so the first entry need not be this test.
        QVERIFY(std::any_of(processes.cbegin(), processes.cend(), [](const je::ProcessInfo& process) {
            return process.commandLine.contains("test_console_input");
        }));
#endif
    }
};

QTEST_GUILESS_MAIN(TestConsoleInput)
#include "test_console_input.moc"
