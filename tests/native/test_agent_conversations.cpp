// 以前的對話：標題與資料夾從哪裡來、哪些不算對話，以及接續的指令。
// Past conversations: where their titles and folders come from, what does not count as one, and the commands that go on with them.

#include "core/AgentConversations.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace je;

namespace {

constexpr qint64 kStart = 1'766'000'000'000;
constexpr qint64 kMinute = 60'000;

QByteArray line(const QJsonObject& json) {
    return QJsonDocument(json).toJson(QJsonDocument::Compact) + '\n';
}

struct Home {
    QTemporaryDir dir;
    ConversationReader reader{UsageFolders::of(QProcessEnvironment(), dir.path())};
    std::atomic_bool cancelled = false;

    /// minutes 大的比較新 / The larger minutes, the newer.
    void write(const QString& name, const QByteArray& content, int minutes) const {
        const QString path = dir.filePath(name);
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(content), content.size());
        QVERIFY(file.flush());
        QVERIFY(file.setFileTime(QDateTime::fromMSecsSinceEpoch(kStart + minutes * kMinute), QFileDevice::FileModificationTime));
    }
    QStringList read(const QString& root = {}) {
        QStringList all;
        for (const PastConversation& each : reader.read(root, cancelled)) {
            all.append(QStringList{each.agent, each.resumeId, each.folder, each.title}.join(u'|'));
        }
        return all;
    }
};

QByteArray claudeUser(const QJsonValue& content, const QString& folder, const QJsonObject& more = {}) {
    QJsonObject json{{"type", "user"}, {"cwd", folder}, {"entrypoint", "cli"}, {"message", QJsonObject{{"role", "user"}, {"content", content}}}};
    for (auto it = more.begin(); it != more.end(); ++it) {
        json.insert(it.key(), it.value());
    }
    return line(json);
}

QByteArray codexStart(const QString& id, const QJsonObject& more = {}) {
    QJsonObject payload{{"id", id}, {"cwd", "C:/work/shop"}, {"source", "cli"}};
    for (auto it = more.begin(); it != more.end(); ++it) {
        payload.insert(it.key(), it.value());
    }
    return line({{"type", "session_meta"}, {"payload", payload}});
}

QByteArray codexUser(const QString& text) {
    return line({{"type", "response_item"},
                 {"payload", QJsonObject{{"type", "message"}, {"role", "user"}, {"content", QJsonArray{QJsonObject{{"type", "input_text"}, {"text", text}}}}}}});
}

}  // namespace

class TestAgentConversations : public QObject {
    Q_OBJECT

private slots:
    void claudeTitles() {
        Home home;
        const QByteArray title = line({{"type", "ai-title"}, {"aiTitle", "Fix the total"}, {"sessionId", "a"}});
        home.write(".claude/projects/shop/a.jsonl", claudeUser("Why is the total wrong?", "C:/work/shop") + title, 5);
        // 使用者改的名稱優先，即使代理後來又寫了一次 / The user's own name wins, even when the agent wrote its own again later.
        home.write(".claude/projects/shop/b.jsonl",
                   claudeUser("Hello", "C:/work/shop") + line({{"type", "custom-title"}, {"customTitle", "Mine"}}) + title, 4);
        // 沒有標題：第一句真的由使用者說的話 / No title: the first thing that the user really said.
        home.write(".claude/projects/shop/c.jsonl",
                   claudeUser("Caveat", "C:/work/shop", {{"isMeta", true}}) + claudeUser("<command-name>/clear</command-name>", "C:/work/shop")
                       + claudeUser(QJsonArray{QJsonObject{{"type", "text"}, {"text", "Add\n  a test"}}}, "C:/work/shop"), 3);
        QCOMPARE(home.read(), QStringList({"Claude Code|a|C:/work/shop|Fix the total", "Claude Code|b|C:/work/shop|Mine", "Claude Code|c|C:/work/shop|Add a test"}));
    }

    void whatIsNoConversation() {
        Home home;
        home.write(".claude/projects/shop/only-facts.jsonl", line({{"type", "mode"}, {"sessionId", "x"}}), 1);
        home.write(".claude/projects/shop/program.jsonl", claudeUser("Run once", "C:/work/shop", {{"entrypoint", "sdk-cli"}}), 2);
        home.write(".claude/projects/shop/a/subagents/agent-1.jsonl", claudeUser("Look around", "C:/work/shop"), 3);
        home.write(".codex/sessions/2026/12/26/exec.jsonl", codexStart("exec", {{"source", "exec"}}) + codexUser("Run once"), 4);
        home.write(".codex/sessions/2026/12/26/child.jsonl", codexStart("child", {{"parent_thread_id", "other"}}), 5);
        home.write(".codex/sessions/2026/12/26/helper.jsonl", codexStart("helper", {{"source", QJsonObject{{"subagent", "review"}}}}), 6);
        QCOMPARE(home.read(), QStringList());
    }

    void codexNamesComeFromItsList() {
        Home home;
        home.write(".codex/sessions/2026/12/26/one.jsonl", codexStart("one") + codexUser("<environment_context>") + codexUser("# AGENTS.md") + codexUser("Sort the list"), 2);
        QCOMPARE(home.read(), QStringList{"Codex|one|C:/work/shop|Sort the list"});
        // 名稱後來才取，紀錄檔沒有變 / The name comes later, while the log stays as it is.
        home.write(".codex/session_index.jsonl", line({{"id", "one"}, {"thread_name", "Old"}}) + line({{"id", "one"}, {"thread_name", "Sorting"}}), 3);
        QCOMPARE(home.read(), QStringList{"Codex|one|C:/work/shop|Sorting"});
    }

    void otherAgents() {
        Home home;
        home.write(".gemini/tmp/shop/.project_root", "C:/work/shop", 0);
        home.write(".gemini/tmp/shop/chats/session-2026-12-26T01-00-abcdef12.jsonl",
                   line({{"sessionId", "abcdef12-3456"}, {"kind", "main"}}) + line({{"type", "user"}, {"content", "Explain this"}}), 5);
        home.write(".gemini/tmp/shop/chats/session-2026-12-25T01-00-99999999.json",
                   line({{"sessionId", "99999999-3456"}, {"messages", QJsonArray{QJsonObject{{"type", "user"}, {"content", "Older one"}}}}}), 4);
        home.write(".qwen/projects/shop/chats/s-q.jsonl",
                   line({{"type", "user"}, {"cwd", "C:/work/shop"}, {"message", QJsonObject{{"role", "user"}, {"parts", QJsonArray{QJsonObject{{"text", "Name it"}}}}}}}), 3);
        home.write(".copilot/session-state/c-1/events.jsonl",
                   line({{"type", "session.start"}, {"data", QJsonObject{{"context", QJsonObject{{"cwd", "C:/work/shop"}}}}}})
                       + line({{"type", "user.message"}, {"data", QJsonObject{{"content", "Draw it"}}}}), 2);
        QCOMPARE(home.read(), QStringList({"Gemini CLI|abcdef12-3456|C:/work/shop|Explain this", "Gemini CLI|99999999-3456|C:/work/shop|Older one",
                                           "Qwen Code|s-q|C:/work/shop|Name it", "Copilot CLI|c-1|C:/work/shop|Draw it"}));
    }

    void onlyThisProject() {
        Home home;
        home.write(".claude/projects/shop/a.jsonl", claudeUser("Here", "C:/work/shop/api"), 1);
        home.write(".claude/projects/other/b.jsonl", claudeUser("Elsewhere", "C:/work/shop2"), 2);
        QCOMPARE(home.read("C:/work/shop"), QStringList{"Claude Code|a|C:/work/shop/api|Here"});
        QCOMPARE(home.read().size(), 2);
    }

    void changedLogsAreReadAgain() {
        Home home;
        home.write(".claude/projects/shop/a.jsonl", claudeUser("Hello", "C:/work/shop"), 1);
        QCOMPARE(home.read(), QStringList{"Claude Code|a|C:/work/shop|Hello"});
        home.write(".claude/projects/shop/a.jsonl", claudeUser("Hello", "C:/work/shop") + line({{"type", "ai-title"}, {"aiTitle", "Greeting"}}), 2);
        QCOMPARE(home.read(), QStringList{"Claude Code|a|C:/work/shop|Greeting"});
        home.cancelled = true;
        QCOMPARE(home.read(), QStringList());
    }

    void commands_data() {
        QTest::addColumn<QString>("agent");
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("command");
        QTest::newRow("Claude Code") << "Claude Code" << "0a1b-2c" << "claude --resume 0a1b-2c";
        QTest::newRow("Codex") << "Codex" << "0a1b" << "codex resume 0a1b";
        QTest::newRow("Copilot CLI") << "Copilot CLI" << "c-1" << "copilot --resume=c-1";
        QTest::newRow("Goose") << "Goose" << "20251108_1" << "goose session --resume --session-id 20251108_1";
        QTest::newRow("unknown agent") << "Aider" << "1" << "";
        QTest::newRow("no id") << "Codex" << "" << "";
        QTest::newRow("an option") << "Codex" << "--yolo" << "";
        QTest::newRow("several words") << "Codex" << "1 --yolo" << "";
        QTest::newRow("a quote") << "Codex" << "1\"" << "";
    }
    void commands() {
        QFETCH(QString, agent);
        QFETCH(QString, id);
        QTEST(resumeCommand(agent, id), "command");
    }
};

QTEST_GUILESS_MAIN(TestAgentConversations)
#include "test_agent_conversations.moc"
