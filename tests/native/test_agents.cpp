// 主視窗裡的 AI 代理：真的終端機裡執行的程式、輔助程式回報的狀態、狀態列、通知與審查。
// AI agents in the main window: a program in a real terminal, states reported by the helper, the status bar, notifications and the
// review.

#include "core/AgentSessions.h"
#include "core/Settings.h"
#include "ui/AgentMonitor.h"
#include "ui/MainWindow.h"
#include "ui/NotificationCenter.h"
#include "ui/ReviewPanel.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"

#include "GitFixture.h"

#include <QTabWidget>
#include <QToolButton>
#include <QtTest>

using Phase = je::AgentSession::Phase;

namespace {

constexpr int kTimeoutMs = 20000;

QByteArray hookEvent(const char* name, const QString& folder) {
    return QStringLiteral(R"({"session_id":"s1","cwd":"%1","hook_event_name":"%2","tool_name":"Bash"})").arg(folder, QLatin1StringView(name)).toUtf8();
}

bool announced(const QWidget& window, const QString& title) {
    const auto& entries = je::NotificationCenter::of(&window)->log().entries();
    return std::any_of(entries.cbegin(), entries.cend(), [&title](const je::NotificationEntry& entry) { return entry.title == title; });
}

}  // namespace

class TestAgents : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        je::openSettings()->clear();
        QDir(QDir(je::configDirectory()).filePath("agents")).removeRecursively();
    }

    void theStatusBarFollowsAnAgentOutsideTheEditor() {
        TestRepo repo;
        repo.init();
        const QString root = QDir::cleanPath(repo.dir.path());
        je::MainWindow window;
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        window.startWith(root);
        auto* agents = window.findChild<je::AgentMonitor*>();
        agents->setDelays(200, 0);
        auto* status = window.findChild<QToolButton*>("AgentStatus");
        QVERIFY(!status->isVisible());
        const auto send = [&](const char* name) { return je::recordAgentEvent(agents->folder(), hookEvent(name, root), "Claude Code", {}); };
        QTRY_VERIFY(QDir(agents->folder()).exists());
        QTest::qWait(300);
        QVERIFY(send("UserPromptSubmit"));
        QTRY_VERIFY_WITH_TIMEOUT(status->isVisible(), kTimeoutMs);
        QCOMPARE(status->text(), QString("Claude Code is working"));
        // 很快就回答的不通知 / Answered quickly, so no notification.
        QVERIFY(send("PermissionRequest"));
        QTRY_COMPARE(status->text(), QString("Claude Code needs you"));
        QVERIFY(send("PostToolUse"));
        QTRY_COMPARE(status->text(), QString("Claude Code is working"));
        QTest::qWait(400);
        QVERIFY(!announced(window, "Claude Code needs you"));
        QVERIFY(send("PermissionRequest"));
        QTRY_VERIFY(announced(window, "Claude Code needs you"));
        QVERIFY(send("Stop"));
        QTRY_COMPARE(status->text(), QString("Claude Code is done"));
        QTRY_VERIFY(announced(window, "Claude Code is done"));
        // 做完的按下去就是審查，看過之後狀態列不再提 / A click on one that is done opens the review, and the status bar then drops it.
        status->click();
        QTRY_VERIFY(window.findChild<je::ReviewPanel*>() != nullptr);
        QVERIFY(!status->isVisible());
        QVERIFY(send("UserPromptSubmit"));
        QTRY_VERIFY(status->isVisible());
        QVERIFY(send("SessionEnd"));
        QTRY_VERIFY(!status->isVisible());
    }

    /// 程式的標題與通知要真的穿過系統的虛擬終端機 / The program's title and notifications really pass through the system's pseudo console.
    void aProgramInTheTerminalIsRecognized() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        TestRepo repo;
        repo.init();
        const QString root = QDir::cleanPath(repo.dir.path());
        je::MainWindow window;
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.resize(1200, 800);
        window.show();
        window.startWith(root);
        auto* agents = window.findChild<je::AgentMonitor*>();
        auto* panel = window.findChild<je::TerminalPanel*>();
        auto* status = window.findChild<QToolButton*>("AgentStatus");
        QFile script(root + "/agent.py");
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("import json, os, subprocess, sys, time\n"
                     "sys.stdout.reconfigure(encoding=\"utf-8\")\n"
                     "def say(text):\n"
                     "    sys.stdout.write(text); sys.stdout.flush()\n"
                     "say(\"\\x1b]0;\\u2810 Fix the total\\x07working\\r\\n\")\n"
                     "input()\n"
                     "say(\"\\x1b]9;Approval requested\\x07\")\n"
                     "input()\n"
                     "say(\"\\x1b]0;\\u2733 Fix the total\\x07done\\r\\n\")\n"
                     "input()\n"
                     "event = {\"session_id\": \"real\", \"cwd\": os.getcwd(), \"hook_event_name\": \"PermissionRequest\", \"tool_name\": \"Edit\"}\n"
                     "subprocess.run([sys.argv[1], \"--agent-event\", \"Claude Code\"], input=json.dumps(event).encode(), check=True)\n"
                     "input()\n");
        script.close();
        QTRY_VERIFY(QDir(agents->folder()).exists());
        QTest::qWait(300);
        panel->show();
        window.findChild<QTabWidget*>();
        je::TerminalWidget* terminal = panel->openCommand({python, script.fileName(), QStringLiteral(JEDITOR_MCP_HELPER)}, root, QProcessEnvironment::systemEnvironment(), "Agent");
        QVERIFY(terminal != nullptr);
        for (QWidget* parent = panel; parent != nullptr; parent = parent->parentWidget()) {
            parent->show();
        }
        const auto enter = [terminal] { QTest::keyClick(terminal, Qt::Key_Return); };
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QString("Fix the total is working"), kTimeoutMs);
        auto* tabs = panel->findChild<QTabWidget*>();
        QVERIFY(!tabs->tabIcon(0).isNull());
        enter();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QString("Fix the total needs you"), kTimeoutMs);
        QCOMPARE(agents->agents().first().message, QString("Approval requested"));
        enter();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QString("Fix the total is done"), kTimeoutMs);
        // 代理自己回報之後就用它的 / Once the agent reports for itself, that is what counts.
        enter();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QString("Claude Code needs you"), kTimeoutMs);
        QCOMPARE(agents->agents().size(), 1);
        QCOMPARE(agents->agents().first().terminal, terminal->name());
        status->click();
        QCOMPARE(panel->currentTerminal(), terminal);
        enter();
        QTRY_VERIFY_WITH_TIMEOUT(agents->agents().isEmpty(), kTimeoutMs);
        QTRY_VERIFY(!status->isVisible());
        QVERIFY(tabs->tabIcon(0).isNull());
    }
};

QTEST_MAIN(TestAgents)
#include "test_agents.moc"
