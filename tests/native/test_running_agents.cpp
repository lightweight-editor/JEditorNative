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
#include <QScopeGuard>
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
/// 設了這個時，測試程式假裝是 wsl.exe，並把參數寫進這個檔案 / With this set the test program acts as wsl.exe and writes its arguments to this file.
constexpr char kFakeWslLog[] = "JEDITOR_TEST_WSL_LOG";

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

auto stopOnFailure(QProcess& program) {
    return qScopeGuard([&program] {
        if (program.state() != QProcess::NotRunning) {
            program.kill();
            program.waitForFinished(kProcessMs);
        }
    });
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

#ifdef Q_OS_WIN
// 只暫停偵錯權限。關掉所有權限也會讓受限帳戶無法進入自己的暫存目錄。
// Disable just the debug privilege. Dropping all privileges also blocks a restricted account from its own temporary folder.
auto suspendDebugPrivilege() {
    HANDLE token = nullptr;
    TOKEN_PRIVILEGES previous{};
    TOKEN_PRIVILEGES disabled{};
    disabled.PrivilegeCount = 1;
    if (LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &disabled.Privileges[0].Luid)
        && OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        DWORD size = 0;
        AdjustTokenPrivileges(token, FALSE, &disabled, sizeof(previous), &previous, &size);
    }
    return qScopeGuard([token, previous]() mutable {
        if (token) {
            if (previous.PrivilegeCount) {
                AdjustTokenPrivileges(token, FALSE, &previous, 0, nullptr, nullptr);
            }
            CloseHandle(token);
        }
    });
}
#endif

/// 讓一個程序像以系統管理員執行的那樣，不給別人讀它的記憶體；其他系統上什麼都不做
/// Makes a process refuse to have its memory read, like one that runs as administrator. Does nothing on other systems.
bool hideMemory(qint64 pid) {
#ifdef Q_OS_WIN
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
        const auto stop = stopOnFailure(program);
        QVERIFY(program.waitForReadyRead(kProcessMs));
        const qint64 real = program.readLine().trimmed().toLongLong();
#ifdef Q_OS_WIN
        const auto restore = suspendDebugPrivilege();
#endif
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
        const auto stop = stopOnFailure(program);
        QVERIFY(program.waitForReadyRead(kProcessMs));
        je::AgentScanner scanner(home.folders);
        const auto find = [&scanner, &shop] {
            const QList<je::RunningAgent> agents = scanner.scan().agents;
            const auto found = std::find_if(agents.cbegin(), agents.cend(), [&shop](const je::RunningAgent& each) { return QFileInfo(each.folder).canonicalFilePath() == shop; });
            return found == agents.cend() ? je::RunningAgent() : *found;
        };
        const auto initial = find();
        QCOMPARE(initial.agent, QString("Codex"));
        QCOMPARE(initial.lineage.constLast(), QCoreApplication::applicationPid());
        QVERIFY(!initial.phase);
        const auto agents = scanner.scan().agents;
        QCOMPARE(std::count_if(agents.cbegin(), agents.cend(), [&shop](const auto& each) {
            return QFileInfo(each.folder).canonicalFilePath() == shop;
        }), 1);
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

    void repliesInOneFolderStayWithTheirProcesses() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON does not name a Python");
        }
        Home home;
        const QString shop = home.path + "/shop";
        const QString script = shop + "/codex.py";
        write(script, "import sys\nprint('ready', flush=True)\nsys.stdin.read()\n");
        QProcess first;
        QProcess second;
        const auto stopFirst = stopOnFailure(first);
        const auto stopSecond = stopOnFailure(second);
        for (auto* program : {&first, &second}) {
            program->setWorkingDirectory(shop);
            program->start(python, {script});
            QVERIFY(program->waitForReadyRead(kProcessMs));
        }

        const auto root = home.path + "/.codex/sessions/2026/12/25/";
        const auto timestamp = QDateTime::currentDateTimeUtc();
        const auto update = [&](const QString& id, int offset, const QString& event) {
            const QString path = root + id + ".jsonl";
            write(path, line({{"type", "session_meta"}, {"payload", QJsonObject{{"id", id}, {"cwd", shop}}}}) + codexEvent(event));
            QFile log(path);
            QVERIFY(log.open(QIODevice::ReadWrite));
            QVERIFY(log.setFileTime(timestamp.addSecs(offset), QFile::FileModificationTime));
        };
        update("a", 2, "task_started");
        update("b", 4, "task_started");
        je::AgentScanner scanner(home.folders);
        const auto pair = [&] {
            QHash<qint64, QString> conversations;
            for (const auto& agent : scanner.scan().agents) {
                if (agent.pid == first.processId() || agent.pid == second.processId()) {
                    conversations.insert(agent.pid, agent.conversation);
                }
            }
            return conversations;
        };
        const auto before = pair();
        QCOMPARE(before.size(), 2);
        QVERIFY(before.values().contains("a") && before.values().contains("b"));
        update("a", 6, "task_complete");
        QCOMPARE(pair(), before);
        update("b", 8, "task_complete");
        QCOMPARE(pair(), before);
        const auto ended = before.value(first.processId());
        first.closeWriteChannel();
        QVERIFY(first.waitForFinished(kProcessMs));
        QCOMPARE(pair().value(second.processId()), before.value(second.processId()));
        update(ended, 10, "task_started");
        QCOMPARE(pair().value(second.processId()), ended);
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
        const auto stop = stopOnFailure(program);
        const auto stopSecond = stopOnFailure(second);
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

    void onlyUsefulDistributionsAreAsked() {
        const QStringList both{"Ubuntu-24.04", "Debian"};
        QCOMPARE(je::runningDistributions("Ubuntu-24.04\r\ndocker-desktop\r\npodman-machine-default\r\nDebian\r\n"), both);
        // 舊版寫出 UTF-16 / Older versions write UTF-16.
        const QString wide = "Ubuntu-24.04\r\ndocker-desktop\r\nDebian\r\n";
        QCOMPARE(je::runningDistributions(QByteArray(reinterpret_cast<const char*>(wide.utf16()), wide.size() * 2)), both);
        QVERIFY(je::runningDistributions("There are no running distributions.\r\n").isEmpty());
        QVERIFY(je::runningDistributions("--shutdown\r\n").isEmpty());
        QVERIFY(je::runningDistributions({}).isEmpty());
        QCOMPARE(je::pathFromWsl("/mnt/d/work/shop", "Debian"), QString("D:/work/shop"));
        QCOMPARE(je::pathFromWsl("/mnt/d", "Debian"), QString("D:/"));
        QCOMPARE(je::pathFromWsl("/mnt/data/shop", "Debian"), QString("//wsl.localhost/Debian/mnt/data/shop"));
        QCOMPARE(je::pathFromWsl("/home/me/shop", "Debian"), QString("//wsl.localhost/Debian/home/me/shop"));
        QCOMPARE(je::pathFromWsl("", "Debian"), QString());
    }

    void agentsInWslAreRead() {
        const auto record = [](const QByteArrayList& fields) { return fields.join('\x1f') + "\x1f\x1e"; };
        const qint64 booted = QDateTime::currentSecsSinceEpoch() - 1000;
        const auto claude = [&](const char* id, qint64 startedAt) {
            return line({{"pid", 40}, {"sessionId", id}, {"cwd", "/mnt/d/work/shop"}, {"startedAt", startedAt}, {"status", "waiting"}, {"waitingFor", "Bash"}, {"name", "Fix the total"}}).trimmed();
        };
        const QByteArray output = record({"clock", QByteArray::number(booted + 1000), "1000.00 50.00"})
                                  + record({"process", "40", "claude", "10000", " 30 7", "/mnt/d/work/shop", "7-1", "claude", claude("s1", (booted + 101) * 1000)})
                                  + record({"process", "50", "node", "20000", " 30 7", "/home/me/api", "", "node\x1d/usr/lib/node_modules/@openai/codex/bin/codex.js\x1d", ""})
                                  + record({"process", "51", "codex", "20100", " 50 30 7", "/home/me/api", "", "/usr/lib/codex\x1d", ""})
                                  + record({"process", "60", "python3.12", "20100", " 7", "/home/me", "", "python3\x1dserver.py\x1d", ""});
        const QList<je::RunningAgent> agents = je::readWslAgents(output, "Debian");
        QCOMPARE(agents.size(), 2);
        QCOMPARE(agents[0].agent, QString("Claude Code"));
        QCOMPARE(agents[0].folder, QString("D:/work/shop"));
        QCOMPARE(agents[0].terminal, QString("7-1"));
        QVERIFY(agents[0].phase == Phase::Waiting);
        QCOMPARE(agents[1].agent, QString("Codex"));
        QCOMPARE(agents[1].pid, 50);
        QCOMPARE(agents[1].folder, QString("//wsl.localhost/Debian/home/me/api"));
        QVERIFY(qAbs(agents[1].since.toSecsSinceEpoch() - (booted + 200)) <= 1);
        // 登記之後才啟動的是別的程式 / One that started after it was registered is another program.
        QVERIFY(je::readWslAgents(record({"clock", QByteArray::number(booted + 1000), "1000.00 50.00"})
                                      + record({"process", "40", "bash", "90000", " 7", "/home/me", "", "bash\x1d", claude("s1", (booted + 101) * 1000)}),
                                  "Debian")
                    .isEmpty());
        QVERIFY(je::readWslAgents("sh: not found", "Debian").isEmpty());

        // 在這個視窗的終端機裡的就能操控；編號是 WSL 裡的，不能當成 Windows 的
        // One in this window's terminal can be controlled. Its number belongs to WSL and must not be taken for one of Windows.
        const QList<je::ListedAgent> rows = je::listAgents({}, {agents, true}, {{50, "7-2"}}, "D:/work/shop");
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].session.terminal, QString("7-1"));
        QCOMPARE(rows[0].distribution, QString("Debian"));
        QCOMPARE(rows[0].pid, 0);
        QCOMPARE(rows[1].session.terminal, QString());
        QVERIFY(rows[0].conversation.isEmpty() && rows[0].session.id != rows[1].session.id);
        // 終端機已經有一列時不會變成兩列 / A terminal that has a row already does not get a second one.
        const je::AgentSession guessed{"terminal:7-1", "", "C:/elsewhere", "7-1", Phase::Working, "", {}};
        QCOMPARE(je::listAgents({guessed}, {agents, true}, {}, {}).size(), 2);
    }

    void wslIsAskedOnlyWhileItRuns() {
        QTemporaryDir dir;
        const QString log = dir.filePath("asked.txt");
        qputenv(kFakeWslLog, log.toUtf8());
        const auto asked = [&log] {
            QFile file(log);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split(u'\n', Qt::SkipEmptyParts) : QStringList();
        };
        je::WslAgents wsl(QCoreApplication::applicationFilePath());
        QVERIFY(wsl.find({{1, "explorer.exe", {}, 0}}).isEmpty());
        QVERIFY(asked().isEmpty());
        const QList<je::ProcessInfo> running{{1, "vmmemWSL", {}, 0}};
        QCOMPARE(wsl.find(running).size(), 1);
        QCOMPARE(asked(), (QStringList{"--list --running --quiet", "--distribution Debian --exec /bin/sh"}));
        // 馬上再問用上一次的答案 / Asked again at once, it gives the last answer.
        QCOMPARE(wsl.find(running).size(), 1);
        QCOMPARE(asked().size(), 2);
        QVERIFY(wsl.find({}).isEmpty());
        qunsetenv(kFakeWslLog);
    }

#ifdef Q_OS_LINUX
    void theScriptFindsAgents() {
        const Home home;
        QVERIFY(QDir().mkpath(home.path + "/bin") && QDir().mkpath(home.path + "/a shop"));
        const QString program = home.path + "/bin/codex";
        QVERIFY(QFile::copy("/bin/sleep", program));
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(je::kAgentTerminalVariable, "7-1");
        environment.insert("HOME", home.path);
        QProcess agent;
        agent.setProcessEnvironment(environment);
        agent.setWorkingDirectory(home.path + "/a shop");
        agent.start(program, {"60"});
        QVERIFY(agent.waitForStarted(kProcessMs));
        home.claude(QString::number(QCoreApplication::applicationPid()) + ".json", QCoreApplication::applicationPid(), "s1", "idle", QDateTime::currentMSecsSinceEpoch());

        QProcess shell;
        shell.setProcessEnvironment(environment);
        shell.start("/bin/sh", QStringList());
        shell.write(je::wslAgentScript());
        shell.closeWriteChannel();
        QVERIFY(shell.waitForFinished(kProcessMs));
        QList<je::RunningAgent> agents = je::readWslAgents(shell.readAllStandardOutput(), "Debian");
        agents.removeIf([&agent](const je::RunningAgent& each) { return each.pid != agent.processId() && each.pid != QCoreApplication::applicationPid(); });
        std::sort(agents.begin(), agents.end(), [](const je::RunningAgent& a, const je::RunningAgent& b) { return a.agent < b.agent; });
        // 測試自己登記成 Claude Code，而它啟動的不算 / The test is registered as Claude Code, and what it started does not count.
        QCOMPARE(agents.size(), 1);
        QCOMPARE(agents[0].agent, QString("Claude Code"));
        QVERIFY(agents[0].phase == Phase::Done);
        QVERIFY(QFile::remove(home.path + "/.claude/sessions/" + QString::number(QCoreApplication::applicationPid()) + ".json"));
        shell.start("/bin/sh", QStringList());
        shell.write(je::wslAgentScript());
        shell.closeWriteChannel();
        QVERIFY(shell.waitForFinished(kProcessMs));
        agents = je::readWslAgents(shell.readAllStandardOutput(), "Debian");
        agents.removeIf([&agent](const je::RunningAgent& each) { return each.pid != agent.processId(); });
        QCOMPARE(agents.size(), 1);
        QCOMPARE(agents[0].agent, QString("Codex"));
        QCOMPARE(agents[0].terminal, QString("7-1"));
        QVERIFY(agents[0].folder.endsWith("/a shop"));
        QVERIFY(agents[0].lineage.contains(QCoreApplication::applicationPid()));
        QVERIFY(qAbs(agents[0].since.secsTo(QDateTime::currentDateTimeUtc())) < 30);
        agent.kill();
        QVERIFY(agent.waitForFinished(kProcessMs));
    }
#endif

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

namespace {

/// 記下參數，再像 wsl.exe 那樣回答；讀到的程式不對就沒有代理 / Writes its arguments down and answers like wsl.exe. With the wrong script there is no agent.
int actAsWsl(const QStringList& arguments) {
    QFile log(qEnvironmentVariable(kFakeWslLog));
    if (!log.open(QIODevice::Append)) {
        return 1;
    }
    log.write(arguments.join(u' ').toUtf8() + '\n');
    if (arguments.contains("--list")) {
        fputs("Debian\ndocker-desktop\n", stdout);
        return 0;
    }
    QFile input;
    const bool isOurs = input.open(stdin, QIODevice::ReadOnly) && input.readAll().simplified() == je::wslAgentScript().simplified();
    fputs(isOurs ? "clock\x1f" "2000\x1f" "1000.0 1.0\x1f\x1e" "process\x1f" "9\x1f" "codex\x1f" "100\x1f" " 1\x1f/home/me\x1f\x1f" "codex\x1d\x1f\x1f\x1e" : "", stdout);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (qEnvironmentVariableIsSet(kFakeWslLog)) {
        return actAsWsl(app.arguments().mid(1));
    }
    TestRunningAgents test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_running_agents.moc"
