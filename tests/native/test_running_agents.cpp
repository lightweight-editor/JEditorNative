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
        // 給別的程式用的，與桌面程式 / Those that serve another program, and desktop programs.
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
        // 沒見過的狀態不猜 / A state it does not know is not guessed.
        home.claude("1.json", self, "s1", "dreaming", startedAt);
        QVERIFY(!scanner.scan().agents.first().phase);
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
        // 直接在終端機裡啟動的 / One that was started directly in the terminal.
        QCOMPARE(je::listAgents({}, scan, {{10, "7-1"}}, {}).first().session.terminal, QString("7-1"));
    }
};

QTEST_GUILESS_MAIN(TestRunningAgents)
#include "test_running_agents.moc"
