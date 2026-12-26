// AI 代理的狀態：hook 事件、終端機看出來的狀態、屬於哪個專案，以及真的輔助程式。
// The state of AI agents: hook events, what a terminal can tell, which project they belong to, and the real helper.

#include "core/AgentSessions.h"
#include "core/VtScreen.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QtTest>

using je::AgentSession;
using Phase = je::AgentSession::Phase;

namespace {

constexpr int kProcessMs = 20000;

QByteArray hookEvent(const char* name, const QJsonObject& more = {}, const QString& session = QStringLiteral("s1"), const QString& cwd = QStringLiteral("C:/work/shop")) {
    QJsonObject json{{"session_id", session}, {"cwd", cwd}, {"hook_event_name", name}};
    for (auto it = more.begin(); it != more.end(); ++it) {
        json.insert(it.key(), it.value());
    }
    return QJsonDocument(json).toJson(QJsonDocument::Compact);
}

}  // namespace

class TestAgentSessions : public QObject {
    Q_OBJECT

private slots:
    void aTurnGoesFromWorkingToWaitingToDone() {
        QTemporaryDir folder;
        const auto send = [&folder](const QByteArray& json) { return je::recordAgentEvent(folder.path(), json, "Claude Code", je::agentTerminalName(1)); };
        const auto now = [&folder] { return je::readAgentSessions(folder.path()).value(0); };
        QVERIFY(send(hookEvent("SessionStart")));
        QCOMPARE(je::readAgentSessions(folder.path()).size(), 0);
        QVERIFY(send(hookEvent("UserPromptSubmit", {{"prompt", "secret text"}})));
        QCOMPARE(now().phase, Phase::Working);
        QCOMPARE(now().agent, QString("Claude Code"));
        QCOMPARE(now().terminal, je::agentTerminalName(1));
        QCOMPARE(now().folder, QString("C:/work/shop"));
        QCOMPARE(now().message, QString());
        QVERIFY(send(hookEvent("PermissionRequest", {{"tool_name", "Bash"}})));
        QCOMPARE(now().phase, Phase::Waiting);
        QCOMPARE(now().message, QString("Bash"));
        const QDateTime since = now().since;
        QVERIFY(send(hookEvent("Notification", {{"notification_type", "permission_prompt"}, {"message", "Claude needs your permission"}})));
        QCOMPARE(now().message, QString("Claude needs your permission"));
        QCOMPARE(now().since, since);
        QVERIFY(send(hookEvent("PostToolUse", {{"tool_name", "Bash"}})));
        QCOMPARE(now().phase, Phase::Working);
        QVERIFY(send(hookEvent("Stop")));
        QCOMPARE(now().phase, Phase::Done);
        // 背景送出的事件可能晚到；閒置提醒也不是在等答案 / Background events may arrive late, and an idle reminder waits for no answer.
        QVERIFY(send(hookEvent("PostToolUse")));
        QVERIFY(send(hookEvent("Notification", {{"notification_type", "idle_prompt"}, {"message", "waiting for your input"}})));
        QCOMPARE(now().phase, Phase::Done);
        QVERIFY(send(hookEvent("SessionEnd")));
        QCOMPARE(je::readAgentSessions(folder.path()).size(), 0);
    }

    void brokenEventsAreIgnored() {
        QTemporaryDir folder;
        QVERIFY(!je::recordAgentEvent(folder.path(), "not json", "x", {}));
        QVERIFY(!je::recordAgentEvent(folder.path(), R"({"hook_event_name":"Stop"})", "x", {}));
        QFile file(folder.filePath("broken.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{");
        file.close();
        QCOMPARE(je::readAgentSessions(folder.path()).size(), 0);
        QVERIFY(!QFile::exists(folder.filePath("broken.json")));
    }

    void agentsOfAnEditorThatEndedAreForgotten() {
        QTemporaryDir folder;
        QProcess editor;
        editor.start(QStringLiteral(JEDITOR_MCP_HELPER), {"--agent-event", "Codex"});
        QVERIFY(editor.waitForStarted());
        editor.closeWriteChannel();
        const QString terminal = QStringLiteral("%1-1").arg(editor.processId());
        QVERIFY(editor.waitForFinished());
        QVERIFY(je::recordAgentEvent(folder.path(), hookEvent("PermissionRequest"), "Codex", terminal));
        QVERIFY(je::readAgentSessions(folder.path()).isEmpty());
    }

    /// 終端機看出來的只在代理沒有回報時才用 / What the terminal can tell counts only while the agent reports nothing itself.
    void hooksTakePrecedenceOverTheTerminal() {
        QTemporaryDir folder;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        QVERIFY(je::saveTerminalAgent(folder.path(), {{}, "Local", "C:/work/shop", je::agentTerminalName(1), Phase::Working, {}, now}));
        QVERIFY(je::saveTerminalAgent(folder.path(), {{}, "Local (2)", "C:/work/shop", je::agentTerminalName(2), Phase::Done, {}, now}));
        QCOMPARE(je::readAgentSessions(folder.path()).size(), 2);
        QVERIFY(je::recordAgentEvent(folder.path(), hookEvent("Stop"), "Codex", je::agentTerminalName(1)));
        QList<AgentSession> sessions = je::readAgentSessions(folder.path());
        QCOMPARE(sessions.size(), 2);
        QVERIFY(std::any_of(sessions.cbegin(), sessions.cend(), [](const AgentSession& each) { return each.agent == "Codex" && each.phase == Phase::Done; }));
        je::forgetTerminalAgents(folder.path(), je::agentTerminalName(1));
        sessions = je::readAgentSessions(folder.path());
        QCOMPARE(sessions.size(), 1);
        QCOMPARE(sessions.first().terminal, je::agentTerminalName(2));
        // 外面的終端機沒有代號，不能因此全部刪掉 / Terminals outside have no name, which must not delete them all.
        QVERIFY(je::recordAgentEvent(folder.path(), hookEvent("Stop"), "Codex", {}));
        je::forgetTerminalAgents(folder.path(), {});
        QCOMPARE(je::readAgentSessions(folder.path()).size(), 2);
    }

    void agentsBelongToTheProjectTheyWorkIn() {
        QTemporaryDir root;
        const QString project = QDir(root.path()).filePath("shop");
        const QString nested = project + "/worktrees/agent";
        QVERIFY(QDir().mkpath(nested) && QDir().mkpath(project + "/src"));
        QFile link(nested + "/.git");
        QVERIFY(link.open(QIODevice::WriteOnly));
        link.write("gitdir: C:/work/shop/.git/worktrees/agent\n");
        link.close();
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const auto session = [&now](const QString& id, const QString& folder, Phase phase, int age) { return AgentSession{id, id, folder, {}, phase, {}, now.addSecs(-age)}; };
        const QList<AgentSession> all{session("working", project, Phase::Working, 1), session("done", project + "/src", Phase::Done, 5),
                                      session("waiting", project, Phase::Waiting, 9), session("nested", nested, Phase::Waiting, 1),
                                      session("other", root.filePath("shop-2"), Phase::Waiting, 1), session("newer", project, Phase::Done, 2)};
        QStringList ids;
        for (const AgentSession& each : je::agentsInProject(all, project)) {
            ids.append(each.id);
        }
        QCOMPARE(ids, QStringList({"waiting", "newer", "done", "working"}));
        QCOMPARE(je::agentsInProject(all, nested).size(), 1);
    }

    /// 等你的在前，做完的看過就不算；走到底再從頭 / Waiting ones first, those done count until seen, and the end leads back to the start.
    void theNextOneThatNeedsYou() {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const auto session = [&now](const QString& id, Phase phase, int age) { return AgentSession{id, id, "C:/work", "7-" + id, phase, {}, now.addSecs(-age)}; };
        const QList<AgentSession> all{session("1", Phase::Done, 9), session("2", Phase::Working, 8), session("3", Phase::Waiting, 1), session("4", Phase::Waiting, 5), session("5", Phase::Done, 2)};
        const auto ids = [](const QList<AgentSession>& sessions) {
            QString text;
            for (const AgentSession& each : sessions) {
                text += each.id;
            }
            return text;
        };
        QCOMPARE(ids(je::agentsThatNeedYou(all, {})), QString("4315"));
        const QList<AgentSession> queue = je::agentsThatNeedYou(all, {all.first().turn(), all.at(2).turn()});
        QCOMPARE(ids(queue), QString("435"));
        QString walked;
        QString last;
        for (int step = 0; step < 4; ++step) {
            const std::optional<AgentSession> next = je::nextAgent(queue, last);
            walked += next->id;
            last = next->turn();
        }
        QCOMPARE(walked, QString("4354"));
        QCOMPARE(je::nextAgent(queue, "gone")->id, QString("4"));
        QVERIFY(!je::nextAgent({}, last));
        // 下一輪又算新的 / Its next turn counts as new.
        QCOMPARE(ids(je::agentsThatNeedYou({session("1", Phase::Done, 0)}, {all.first().turn()})), QString("1"));
    }

    void seenTurnsAreShared() {
        QTemporaryDir folder;
        const QString agents = folder.filePath("agents");
        QVERIFY(je::readSeenTurns(agents).isEmpty());
        QVERIFY(je::addSeenTurns(agents, {"1-1@5", "1-2@6"}));
        QVERIFY(je::addSeenTurns(agents, {"1-1@5", "1-1@9"}));
        QCOMPARE(je::readSeenTurns(agents), QStringList({"1-2@6", "1-1@5", "1-1@9"}));
        QStringList many;
        for (int i = 0; i < 500; ++i) {
            many.append(QStringLiteral("1-3@%1").arg(i));
        }
        QVERIFY(je::addSeenTurns(agents, many));
        QCOMPARE(je::readSeenTurns(agents).size(), 200);
        QCOMPARE(je::readSeenTurns(agents).last(), many.last());
        // 不會被當成代理 / It is not taken for an agent.
        QVERIFY(je::readAgentSessions(agents).isEmpty());
        QCOMPARE(je::readSeenTurns(agents).size(), 200);
    }

    void titlesTellWorkFromRest() {
        QVERIFY(je::titleShowsWork(QString(u"\u2810 Fix the total")));
        QVERIFY(!je::titleShowsWork(QString(u"\u2733 Fix the total")));
        QVERIFY(!je::titleShowsWork(QString()));
        QCOMPARE(je::titleWithoutStatus(QString(u"\u2810 Fix the total")), QString("Fix the total"));
        QCOMPARE(je::titleWithoutStatus(QString(u"\u2733 Fix the total")), QString("Fix the total"));
        QCOMPARE(je::titleWithoutStatus("bash"), QString("bash"));
    }

    void theTerminalTellsWithoutHooks() {
        je::TerminalAgent claude;
        QVERIFY(!claude.titleChanged("bash"));
        QVERIFY(!claude.attention({}));
        QVERIFY(claude.titleChanged(QString(u"\u2810 Fix it")));
        QVERIFY(!claude.titleChanged(QString(u"\u2802 Fix it")));
        QCOMPARE(claude.phase(), Phase::Working);
        QVERIFY(claude.titleChanged(QString(u"\u2733 Fix it")));
        QCOMPARE(claude.phase(), Phase::Done);
        QVERIFY(!claude.attention("Claude is waiting for your input"));
        QVERIFY(claude.submitted());
        QCOMPARE(claude.phase(), std::nullopt);
        // 等你確認時標題還在轉 / The title still spins while it waits for approval.
        QVERIFY(claude.titleChanged(QString(u"\u2810 Fix it")));
        QVERIFY(claude.attention({}));
        QCOMPARE(claude.phase(), Phase::Waiting);
        QVERIFY(claude.submitted());
        QCOMPARE(claude.phase(), Phase::Working);
        QVERIFY(claude.attention("Permission needed"));
        QVERIFY(!claude.titleChanged(QString(u"\u2733 Fix it")));
        QCOMPARE(claude.phase(), Phase::Waiting);

        je::TerminalAgent codex;
        QVERIFY(codex.attention("Approval requested: pytest"));
        QCOMPARE(codex.phase(), Phase::Waiting);
        QCOMPARE(codex.message(), QString("Approval requested: pytest"));
        QVERIFY(codex.submitted());
        QCOMPARE(codex.phase(), std::nullopt);
    }

    void theScreenCountsBellsAndNotifications() {
        je::VtScreen screen(80, 24);
        screen.feed(u"\x1b]0;title\x07");
        QCOMPARE(screen.attentionCount(), 0);
        screen.feed(u"\x07");
        QCOMPARE(screen.attentionCount(), 1);
        QCOMPARE(screen.attentionText(), QString());
        screen.feed(u"\x1b]9;Approval requested: pytest; then lint\x1b\\");
        QCOMPARE(screen.attentionCount(), 2);
        QCOMPARE(screen.attentionText(), QString("Approval requested: pytest; then lint"));
        screen.feed(u"\x1b]777;notify;Codex;Turn complete\x07");
        QCOMPARE(screen.attentionText(), QString("Codex: Turn complete"));
        // 進度與目前資料夾不是通知 / Progress and the current folder are no notifications.
        screen.feed(u"\x1b]9;4;1;50\x07\x1b]9;9;C:/work\x07\x1b]9;\x07\x1b]8;;http://example.invalid\x07");
        QCOMPARE(screen.attentionCount(), 3);
    }

    void hooksRunTheHelperWithoutAShell() {
        const QJsonObject claude = je::claudeStatusHooks("C:/Program Files/JEditor/JEditorMcp.exe").value("hooks").toObject();
        for (const char* name : {"UserPromptSubmit", "PermissionRequest", "PreToolUse", "PostToolUse", "Notification", "Stop", "StopFailure", "Interrupt", "SessionEnd"}) {
            const QJsonObject handler = claude.value(QLatin1StringView(name)).toArray().first().toObject().value("hooks").toArray().first().toObject();
            QCOMPARE(handler.value("command").toString(), QString("C:/Program Files/JEditor/JEditorMcp.exe"));
            QCOMPARE(handler.value("args").toArray(), QJsonArray({"--agent-event", "Claude Code"}));
            QCOMPARE(handler.value("async").toBool(), QLatin1StringView(name) == "PostToolUse");
        }
        const auto codexCommand = [](const QString& helper) {
            const QJsonObject hooks = je::codexStatusHooks(helper).value("hooks").toObject();
            return hooks.value("Stop").toArray().first().toObject().value("hooks").toArray().first().toObject().value("command").toString();
        };
        QCOMPARE(codexCommand("C:/JEditorMcp.exe"), QString("C:/JEditorMcp.exe --agent-event Codex"));
        QCOMPARE(codexCommand("C:/My Apps/JEditorMcp.exe"), QString("\"C:/My Apps/JEditorMcp.exe\" --agent-event Codex"));
    }

    void theHelperRecordsWhatTheHookSends() {
        QTemporaryDir config;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert("JEDITOR_CONFIG_DIR", config.path());
        environment.insert(je::kAgentTerminalVariable, je::agentTerminalName(3));
        QProcess helper;
        helper.setProcessEnvironment(environment);
        // 工具的輸出可能很大 / A tool's output can be large.
        const QByteArray json = hookEvent("PermissionRequest", {{"tool_name", "Bash"}, {"tool_response", QString(4 * 1024 * 1024, 'x')}});
        QElapsedTimer clock;
        clock.start();
        helper.start(QStringLiteral(JEDITOR_MCP_HELPER), {"--agent-event", "Codex"});
        helper.write(json);
        helper.closeWriteChannel();
        QVERIFY(helper.waitForFinished(kProcessMs));
        qInfo("the helper took %lld ms", clock.elapsed());
        QCOMPARE(helper.exitCode(), 0);
        QCOMPARE(helper.readAllStandardOutput(), QByteArray());
        const QList<AgentSession> sessions = je::readAgentSessions(QDir(config.path()).filePath("agents"));
        QCOMPARE(sessions.size(), 1);
        QCOMPARE(sessions.first().agent, QString("Codex"));
        QCOMPARE(sessions.first().terminal, je::agentTerminalName(3));
        QCOMPARE(sessions.first().phase, Phase::Waiting);
    }
};

QTEST_GUILESS_MAIN(TestAgentSessions)
#include "test_agent_sessions.moc"
