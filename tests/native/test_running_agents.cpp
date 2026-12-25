// 掃描執行中的代理：認出程式、Claude Code 登記的工作階段、對上 Codex 的紀錄，以及和回報過的狀態合在一起。
// Scanning for running agents: recognizing programs, the sessions Claude Code registers, matching Codex with its log, and joining them with
// what was reported.

#include "core/ProcessList.h"
#include "core/RunningAgents.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <sddl.h>
#endif

using Phase = je::AgentSession::Phase;

namespace {

constexpr int kProcessMs = 20000;
constexpr qint64 kHourMs = 60 * 60 * 1000;

QByteArray line(const QJsonObject& json) {
    return QJsonDocument(json).toJson(QJsonDocument::Compact) + '\n';
}

QString now() {
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

/// 欄位順序照真的檔案：種類在最前面 / The fields in the order of the real files, which put the kind first.
QByteArray codexEvent(const QString& kind) {
    return QStringLiteral(R"j({"timestamp":"%1","type":"event_msg","payload":{"type":"%2"}})j").arg(now(), kind).toUtf8() + '\n';
}

void write(const QString& path, const QByteArray& content, QIODevice::OpenMode mode = QIODevice::WriteOnly) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(mode));
    QCOMPARE(file.write(content), content.size());
}

struct Home {
    QTemporaryDir dir;
    QString path = QFileInfo(dir.path()).canonicalFilePath();
    je::UsageFolders folders = je::UsageFolders::of(QProcessEnvironment(), path);

    void claude(const QString& file, qint64 pid, const QString& id, const QString& status, qint64 startedAt) const {
        write(path + "/.claude/sessions/" + file,
              line({{"pid", pid}, {"sessionId", id}, {"cwd", "C:/work/shop"}, {"startedAt", startedAt}, {"statusUpdatedAt", startedAt}, {"status", status}, {"name", "Fix the total"}}));
    }
};

/// 讓一個程序像以系統管理員執行的那樣，不給別人讀它的記憶體；其他系統上什麼都不做
/// Makes a process refuse to have its memory read, like one that runs as administrator. Does nothing on other systems.
bool hideMemory(qint64 pid) {
#ifdef Q_OS_WIN
    // 系統管理員的偵錯權限會略過這個限制，所以測試程式自己先放掉 / An administrator's debug privilege ignores the limit, so the test gives it up.
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &token) != 0) {
        AdjustTokenPrivileges(token, TRUE, nullptr, 0, nullptr, nullptr);
        CloseHandle(token);
    }
    HANDLE process = OpenProcess(WRITE_DAC, FALSE, static_cast<DWORD>(pid));
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    // 每個人只能查詢、等待與結束它（0x101001）/ Everyone may only query, wait for and end it (0x101001).
    const bool made = ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;0x101001;;;WD)", SDDL_REVISION_1, &descriptor, nullptr) != 0;
    const bool set = made && process != nullptr && SetKernelObjectSecurity(process, DACL_SECURITY_INFORMATION, descriptor) != 0;
    LocalFree(descriptor);
    if (process != nullptr) {
        CloseHandle(process);
    }
    return set;
#else
    Q_UNUSED(pid)
    return false;
#endif
}

je::RunningAgent claude(const QString& id, std::optional<Phase> phase, const QDateTime& since, const QList<qint64>& above = {}) {
    return {.pid = 10, .agent = "Claude Code", .folder = "C:/work/shop", .conversation = id, .title = "Title", .phase = phase, .since = since, .lineage = QList<qint64>{10} + above};
}

}  // namespace

class TestRunningAgents : public QObject {
    Q_OBJECT

private slots:
    void programsAreRecognized_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("command");
        QTest::addColumn<QString>("agent");
        QTest::newRow("codex") << "codex.exe" << R"("C:\tools\codex.exe" --model x)" << "Codex";
        QTest::newRow("npm on Windows") << "node.exe" << R"("C:\Program Files\nodejs\node.exe" "C:\npm\node_modules\@google\gemini-cli\bundle\gemini.js")" << "Gemini CLI";
        QTest::newRow("npm elsewhere") << "node" << "node --no-warnings /usr/local/bin/gemini" << "Gemini CLI";
        QTest::newRow("renamed main thread") << "MainThread" << "node /usr/lib/node_modules/@github/copilot/index.js" << "Copilot CLI";
        QTest::newRow("Python") << "python3" << "/usr/bin/python3 /home/me/.local/bin/aider --yes" << "Aider";
        QTest::newRow("Antigravity") << "agy.exe" << R"("C:\Users\me\AppData\Local\agy\bin\agy.exe" --continue)" << "Antigravity CLI";
        QTest::newRow("Kimi") << "node" << "node /usr/lib/node_modules/@moonshot-ai/kimi-code/dist/index.js" << "Kimi CLI";
        QTest::newRow("Pi") << "node" << "node /usr/local/bin/pi" << "Pi";
        QTest::newRow("Goose") << "goose" << "goose session" << "Goose";
        QTest::newRow("Amp") << "node.exe" << R"(node "C:\npm\node_modules\@sourcegraph\amp\dist\main.js")" << "Amp";
        QTest::newRow("prompt with a common word") << "crush" << "crush run explain the server" << "Crush";
        // 名稱是常見的字，腳本不算 / The name is a common word, so a script does not count.
        QTest::newRow("script called pi") << "python3" << "python3 pi.py" << "";
        QTest::newRow("script of an agent") << "python3" << "python3 /home/me/.gemini/antigravity-cli/brain/x/check.py" << "";
        // 給別的程式用的，與桌面程式 / Those that serve another program, and desktop programs.
        QTest::newRow("background server") << "agy.exe" << "agy.exe server --port 0" << "";
        QTest::newRow("OpenCode server") << "opencode" << "opencode --print-logs serve" << "";
        QTest::newRow("editor's agent") << "node" << "node /usr/local/bin/gemini --experimental-acp" << "";
        QTest::newRow("desktop program") << "Goose.exe" << R"("C:\Users\me\AppData\Local\Goose\Goose.exe" --type=renderer)" << "";
        QTest::newRow("app server") << "codex.exe" << R"("C:\tools\codex.exe" app-server --listen stdio)" << "";
        QTest::newRow("Store app") << "Copilot.exe" << R"("C:\Program Files\WindowsApps\Microsoft.Copilot_1\Copilot.exe")" << "";
        QTest::newRow("Python on a Mac") << "Python" << "/opt/Python.framework/Versions/3.12/Resources/Python.app/Contents/MacOS/Python /opt/bin/aider" << "Aider";
        QTest::newRow("Mac app") << "codex" << "/Applications/Codex.app/Contents/MacOS/codex" << "";
        // 只是提到名稱 / It only mentions the name.
        QTest::newRow("argument") << "python3" << "python3 train.py codex" << "";
        QTest::newRow("editor") << "vim" << "vim codex.md" << "";
        QTest::newRow("unreadable") << "node" << "" << "";
    }
    void programsAreRecognized() {
        QFETCH(QString, name);
        QFETCH(QString, command);
        QTEST(je::agentOfProcess(name, command), "agent");
    }

    void processesAreDescribed() {
        const qint64 self = QCoreApplication::applicationPid();
        const QList<je::ProcessInfo> all = je::allProcesses();
        const auto own = std::find_if(all.cbegin(), all.cend(), [self](const je::ProcessInfo& each) { return each.pid == self; });
        QVERIFY(own != all.cend());
        QVERIFY(own->parent > 0);
        const je::ProcessOrigin origin = je::processOrigin(self);
        QVERIFY(origin.started.isValid());
        QVERIFY(std::abs(origin.started.secsTo(QDateTime::currentDateTimeUtc())) < 600);
        QCOMPARE(QFileInfo(origin.folder).canonicalFilePath(), QFileInfo(QDir::currentPath()).canonicalFilePath());
        QVERIFY(!je::processOrigin(0x7ffffff0).started.isValid());
#ifdef Q_OS_UNIX
        // 別的使用者的程序也要知道還在不在 / Whether another user's process still runs has to be known as well.
        QVERIFY(je::processOrigin(1).started.isValid());
#endif
    }

    void claudeSessionsAreFound() {
        Home home;
        const qint64 self = QCoreApplication::applicationPid();
        QVERIFY(!je::AgentScanner(home.folders).scan().knowsEveryClaude);
        const qint64 startedAt = QDateTime::currentMSecsSinceEpoch();
        home.claude("1.json", self, "s1", "busy", startedAt);
        // 已經結束的，與編號後來給了別的程式的 / One that has ended, and one whose number went to another program later.
        home.claude("2.json", 0x7ffffff0, "s2", "idle", startedAt);
        home.claude("3.json", self, "s3", "idle", startedAt - 100 * kHourMs);
        write(home.path + "/.claude/sessions/4.json", "{ not json");
        je::AgentScanner scanner(home.folders);
        je::AgentScan scan = scanner.scan();
        QVERIFY(scan.knowsEveryClaude);
        scan.agents.removeIf([](const je::RunningAgent& agent) { return agent.agent != u"Claude Code"; });
        QCOMPARE(scan.agents.size(), 1);
        const je::RunningAgent& agent = scan.agents.first();
        QCOMPARE(agent.conversation, QString("s1"));
        QCOMPARE(agent.folder, QString("C:/work/shop"));
        QCOMPARE(agent.title, QString("Fix the total"));
        QVERIFY(agent.phase == Phase::Working);
        QVERIFY(agent.lineage.size() > 1);
        QCOMPARE(agent.lineage.first(), self);
        QVERIFY(agent.answer.isEmpty());
        // 停下來之後，它最後說的話在對話的紀錄裡；資料夾的名稱不照規則時也找得到
        // Once it stopped, what it said last is in the conversation's log, which is found even when its folder has an unusual name.
        const auto said = [](const char* text) {
            return line({{"type", "assistant"}, {"message", QJsonObject{{"role", "assistant"}, {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}}}}});
        };
        write(home.path + "/.claude/projects/unusual/s1.jsonl", said("It is **3** now."));
        home.claude("1.json", self, "s1", "idle", startedAt);
        QCOMPARE(scanner.scan().agents.first().answer, QString("It is 3 now."));
        QCOMPARE(je::listAgents({}, scanner.scan(), {}, {}).first().answer, QString("It is 3 now."));
        home.claude("1.json", self, "s1", "busy", startedAt);
        QVERIFY(scanner.scan().agents.first().answer.isEmpty());
        // 沒見過的狀態不猜 / A state it does not know is not guessed.
        home.claude("1.json", self, "s1", "dreaming", startedAt);
        QVERIFY(!scanner.scan().agents.first().phase);
    }

    // 一般權限的編輯器也要看得到以系統管理員執行的代理 / An editor with ordinary rights has to see agents that run as administrator.
    void agentsWithMoreRightsAreFound() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Home home;
        const QString shop = home.path + "/shop";
        // 用真正的直譯器，uv 的啟動器還會再開一個 / The real interpreter, since uv's launcher starts another one.
        write(shop + "/codex.py", "import os, sys\nprint(os.getpid(), flush=True)\nsys.stdin.read()\n");
        QProcess program;
        program.setWorkingDirectory(shop);
        program.start(python, {shop + "/codex.py"});
        QVERIFY(program.waitForReadyRead(kProcessMs));
        const qint64 real = program.readLine().trimmed().toLongLong();
        const bool isHidden = hideMemory(program.processId()) && (real == program.processId() || hideMemory(real));
#ifdef Q_OS_WIN
        QVERIFY(isHidden);
#endif
        QCOMPARE(je::processOrigin(real).folder.isEmpty(), isHidden);
        QVERIFY(je::processOrigin(real).started.isValid());
        home.claude("1.json", real, "s1", "busy", QDateTime::currentMSecsSinceEpoch());
        write(home.path + "/.codex/sessions/2026/12/25/own.jsonl",
              line({{"type", "session_meta"}, {"payload", QJsonObject{{"id", "c1"}, {"cwd", shop}}}}) + codexEvent("task_started"));
        QList<je::RunningAgent> agents = je::AgentScanner(home.folders).scan().agents;
        const auto find = [&agents](const QString& conversation) {
            return std::any_of(agents.cbegin(), agents.cend(), [&](const je::RunningAgent& each) { return each.conversation == conversation && !each.folder.isEmpty() && each.phase == Phase::Working; });
        };
        QVERIFY(find("s1"));
        // 這台電腦上可能還有真的 Codex 看不到資料夾，那就不猜 / A real Codex here may hide its folder as well, and then there is no guessing.
        const auto hidden = std::count_if(agents.cbegin(), agents.cend(), [](const je::RunningAgent& each) { return each.agent == u"Codex" && each.folder.isEmpty(); });
        QVERIFY(find("c1") || hidden > 1);
        program.kill();
        QVERIFY(program.waitForFinished(kProcessMs));
    }

    void codexIsMatchedWithItsLog() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Home home;
        const QString shop = home.path + "/shop";
        write(shop + "/codex.py", "import sys\nprint('ready', flush=True)\nsys.stdin.read()\n");
        QProcess program;
        program.setWorkingDirectory(shop);
        program.start(python, {shop + "/codex.py"});
        QVERIFY(program.waitForReadyRead(kProcessMs));
        je::AgentScanner scanner(home.folders);
        const auto find = [&scanner, &shop] {
            const QList<je::RunningAgent> agents = scanner.scan().agents;
            const auto found = std::find_if(agents.cbegin(), agents.cend(), [&shop](const je::RunningAgent& each) { return QFileInfo(each.folder).canonicalFilePath() == shop; });
            return found == agents.cend() ? je::RunningAgent() : *found;
        };
        QCOMPARE(find().agent, QString("Codex"));
        QVERIFY(!find().phase);
        const QString logs = home.path + "/.codex/sessions/2026/12/25/";
        const auto meta = [](const QString& id, const QString& folder, const QString& parent = {}) {
            return line({{"type", "session_meta"}, {"payload", QJsonObject{{"id", id}, {"cwd", folder}, {"parent_thread_id", parent}}}});
        };
        // 別的資料夾的、子代理的，都不是它 / Neither the one of another folder nor the sub-agent's is it.
        write(logs + "own.jsonl", meta("c1", shop) + codexEvent("task_started"));
        write(logs + "child.jsonl", meta("c2", shop, "c1") + codexEvent("task_complete"));
        write(logs + "other.jsonl", meta("c3", home.path) + codexEvent("task_complete"));
        QCOMPARE(find().conversation, QString("c1"));
        QVERIFY(find().phase == Phase::Working);
        QTest::qWait(20);
        write(logs + "own.jsonl", codexEvent("task_complete"), QIODevice::Append);
        QVERIFY(find().phase == Phase::Done);
        program.closeWriteChannel();
        QVERIFY(program.waitForFinished(kProcessMs));
        QVERIFY(find().agent.isEmpty());
    }

    /// 其他代理也對得上自己的紀錄 / Other agents are matched with their records as well.
    void otherAgentsAreMatchedWithTheirLogs() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Home home;
        const QString shop = home.path + "/shop";
        QProcess program;
        for (const char* name : {"qwen.py", "kimi.py"}) {
            write(shop + u'/' + name, "import sys\nprint('ready', flush=True)\nsys.stdin.read()\n");
        }
        program.setWorkingDirectory(shop);
        program.start(python, {shop + "/qwen.py"});
        QProcess second;
        second.setWorkingDirectory(shop);
        second.start(python, {shop + "/kimi.py"});
        QVERIFY(program.waitForReadyRead(kProcessMs) && second.waitForReadyRead(kProcessMs));
        const auto record = [&shop](const char* type) { return line({{"uuid", type}, {"timestamp", now()}, {"type", type}, {"cwd", shop}}); };
        write(home.path + "/.qwen/projects/x/chats/q-1.jsonl", record("user"));
        write(home.path + "/.kimi-code/workspaces.json", line({{"workspaces", QJsonObject{{"w1", QJsonObject{{"root", shop}}}}}}));
        write(home.path + "/.kimi-code/sessions/w1/k-1/agents/main/wire.jsonl", "{}\n");
        je::AgentScanner scanner(home.folders);
        const auto find = [&](const QString& agent) {
            for (const je::RunningAgent& each : scanner.scan().agents) {
                if (each.agent == agent && QFileInfo(each.folder).canonicalFilePath() == shop) {
                    return each;
                }
            }
            return je::RunningAgent();
        };
        QCOMPARE(find("Qwen Code").conversation, QString("q-1"));
        QVERIFY(find("Qwen Code").phase == Phase::Working);
        write(home.path + "/.qwen/projects/x/chats/q-1.jsonl", record("assistant"), QIODevice::Append);
        QVERIFY(find("Qwen Code").phase == Phase::Done);
        // Kimi 不留下狀態，但知道是哪一段對話，所以仍有花費 / Kimi leaves no state, but its conversation is known, and with it the cost.
        QCOMPARE(find("Kimi CLI").conversation, QString("k-1"));
        QVERIFY(!find("Kimi CLI").phase);
        for (QProcess* each : {&program, &second}) {
            each->closeWriteChannel();
            QVERIFY(each->waitForFinished(kProcessMs));
        }
    }

    void programsThatWouldEndWithAnAgentAreFound() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        const qint64 self = QCoreApplication::applicationPid();
        QVERIFY(je::processUse(self).memory > 0);
        QVERIFY(!je::processUse(0x7ffffff0).started.isValid());
        const QTemporaryDir dir;
        // 一開始就帶起一個輔助程式，過了一陣子才啟動伺服器；它結束時兩個都會跟著結束
        // It brings up a helper at once and starts a server only after a while. Both end when it does.
        write(dir.filePath("agent.py"), "import os, subprocess, sys, time\n"
                                        "def start(name):\n"
                                        "    return subprocess.Popen([sys.executable, '-c', 'import sys; sys.stdin.read()', name], stdin=subprocess.PIPE)\n"
                                        "helper = start('the-helper')\n"
                                        "time.sleep(7)\n"
                                        "server = start('the-server')\n"
                                        "open('pid', 'w').write(str(os.getpid()))\n"
                                        "sys.stdin.read()\n");
        QProcess agent;
        agent.setWorkingDirectory(dir.path());
        agent.start(python, {dir.filePath("agent.py")});
        QProcess other;
        other.start(python, {"-c", "import sys; sys.stdin.read()", "the-other"});
        QVERIFY(agent.waitForStarted(kProcessMs) && other.waitForStarted(kProcessMs));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(dir.filePath("pid")).size() > 0, kProcessMs);
        QFile file(dir.filePath("pid"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const qint64 pid = file.readAll().toLongLong();
        QTRY_COMPARE_WITH_TIMEOUT(je::programsBesideAgent(pid, pid).size(), 1, kProcessMs);
        QVERIFY(je::programsBesideAgent(pid, pid).first().endsWith("the-server"));
        // 同一個終端機裡別的程式也會跟著結束 / Another program in the same terminal would end as well.
        const QStringList both = je::programsBesideAgent(pid, self);
        QCOMPARE(both.size(), 2);
        QVERIFY(both.last().endsWith("the-other"));
        const je::ProcessChildren children = je::childrenOf(je::allProcesses());
        QVERIFY(je::memoryWith(pid, children) > je::processUse(pid).memory);
        for (QProcess* process : {&agent, &other}) {
            process->closeWriteChannel();
            QVERIFY(process->waitForFinished(kProcessMs));
        }
    }

    void oneRowForEachAgent() {
        const QDateTime then = QDateTime::currentDateTimeUtc().addSecs(-100);
        const je::AgentSession hooked{"s1", "Claude Code", "C:/work/shop", "", Phase::Waiting, "Bash", then};
        const je::AgentSession guessed{"terminal:7-1", "", "C:/work/shop", "7-1", Phase::Working, "", then};
        const je::AgentSession gone{"s9", "Claude Code", "C:/work/shop", "", Phase::Working, "", then};
        const je::AgentSession codex{"c9", "Codex", "C:/work/shop", "", Phase::Done, "", then};
        je::AgentScan scan{{claude("s1", Phase::Working, then.addSecs(-5)), claude("s2", Phase::Done, then, {50, 7})}, true};
        QList<je::ListedAgent> rows = je::listAgents({hooked, guessed, gone, codex}, scan, {{50, "7-1"}}, {});
        QCOMPARE(rows.size(), 3);
        // hook 說它在等你，比登記的準 / The hook says that it waits, which is more exact than what was registered.
        QCOMPARE(rows.at(0).session, hooked);
        QCOMPARE(rows.at(0).title, QString("Title"));
        const auto inTerminal = std::find_if(rows.cbegin(), rows.cend(), [](const je::ListedAgent& row) { return row.session.terminal == u"7-1"; });
        QVERIFY(inTerminal != rows.cend());
        QCOMPARE(inTerminal->conversation, QString("s2"));
        QCOMPARE(inTerminal->session.agent, QString("Claude Code"));
        QVERIFY(inTerminal->session.phase == Phase::Done);
        // hook 漏掉了結尾 / The hooks missed the end.
        scan.agents = {claude("s1", Phase::Done, then.addSecs(5))};
        QVERIFY(je::listAgents({hooked}, scan, {}, {}).first().session.phase == Phase::Done);
        // 終端機沒有任何跡象，仍然知道它在哪裡；不知道狀態的照樣列出 / Found in its terminal without any sign from it, and listed without a known state.
        scan.agents = {claude("s3", std::nullopt, then, {60, 50})};
        rows = je::listAgents({}, scan, {{50, "7-1"}}, {});
        QCOMPARE(rows.first().session.terminal, QString("7-1"));
        QVERIFY(!rows.first().knowsPhase);
        QVERIFY(rows.first().session.reportsItself());
        // 紀錄只知道 Codex 還沒做完，終端機知道它在等你；Claude Code 自己的登記分得出來
        // The log only knows that Codex is not done, while the terminal knows that it waits. What Claude Code registers tells them apart.
        je::AgentSession asking = guessed;
        asking.phase = Phase::Waiting;
        je::RunningAgent codexRun = claude("c1", Phase::Working, then.addSecs(5), {50});
        codexRun.agent = "Codex";
        QVERIFY(je::listAgents({asking}, {{codexRun}, false}, {{50, "7-1"}}, {}).first().session.phase == Phase::Waiting);
        codexRun.phase = Phase::Done;
        QVERIFY(je::listAgents({asking}, {{codexRun}, false}, {{50, "7-1"}}, {}).first().session.phase == Phase::Done);
        QVERIFY(je::listAgents({asking}, {{claude("s4", Phase::Working, then.addSecs(5), {50})}, false}, {{50, "7-1"}}, {}).first().session.phase == Phase::Working);
        // 直接在終端機裡啟動的 / One that was started directly in the terminal.
        QCOMPARE(je::listAgents({}, scan, {{10, "7-1"}}, {}).first().session.terminal, QString("7-1"));
    }
};

QTEST_GUILESS_MAIN(TestRunningAgents)
#include "test_running_agents.moc"
