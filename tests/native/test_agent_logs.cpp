// 各家代理自己留下的紀錄：在哪裡、每次用了多少、屬於哪段對話，以及這一輪結束了沒有。內容照各代理公開的格式寫，資料庫也是真的。
// The records that each agent keeps: where they are, what each request used, which conversation it belongs to and whether the turn is over.
// The content follows the agents' published formats, and the databases are real ones.

#include "core/AgentUsage.h"
#include "core/SqliteReader.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLibrary>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

using Phase = je::AgentSession::Phase;

namespace {

const std::atomic_bool kGoOn = false;
constexpr char kTime[] = "2026-12-20T10:00:00.000Z";
constexpr qint64 kMs = 1'797'933'600'000;

QByteArray line(const QJsonObject& json) {
    return QJsonDocument(json).toJson(QJsonDocument::Compact) + '\n';
}

void write(const QString& path, const QByteArray& content, QIODevice::OpenMode mode = QIODevice::WriteOnly) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(mode));
    QCOMPARE(file.write(content), content.size());
}

/// 可以寫入的連線，扮演代理 / A connection that can write, playing the agent.
class Writer {
public:
    explicit Writer(const QString& path) {
#if defined(Q_OS_WIN)
        library_.setFileName("winsqlite3");
#elif defined(Q_OS_MACOS)
        library_.setFileName("/usr/lib/libsqlite3.dylib");
#else
        library_.setFileNameAndVersion("sqlite3", 0);
#endif
        QDir().mkpath(QFileInfo(path).absolutePath());
        reinterpret_cast<int (*)(const char*, void**)>(library_.resolve("sqlite3_open"))(path.toUtf8().constData(), &database_);
    }
    ~Writer() { reinterpret_cast<int (*)(void*)>(library_.resolve("sqlite3_close"))(database_); }
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

    bool run(const QByteArray& sql) {
        using Exec = int (*)(void*, const char*, void*, void*, char**);
        return reinterpret_cast<Exec>(library_.resolve("sqlite3_exec"))(database_, sql.constData(), nullptr, nullptr, nullptr) == 0;
    }

private:
    QLibrary library_;
    void* database_ = nullptr;
};

QByteArray quoted(const QJsonObject& json) {
    return '\'' + QJsonDocument(json).toJson(QJsonDocument::Compact).replace('\'', "''") + '\'';
}

QByteArray varint(quint64 value) {
    QByteArray bytes;
    for (; value >= 0x80; value >>= 7) {
        bytes.append(static_cast<char>((value & 0x7f) | 0x80));
    }
    return bytes.append(static_cast<char>(value));
}
QByteArray number(int field, quint64 value) {
    return varint(static_cast<quint64>(field) << 3) + varint(value);
}
QByteArray bytes(int field, const QByteArray& content) {
    return varint(static_cast<quint64>(field) << 3 | 2) + varint(static_cast<quint64>(content.size())) + content;
}
QByteArray hex(const QByteArray& blob) {
    return "X'" + blob.toHex() + '\'';
}
QByteArray protoTime(qint64 ms) {
    return number(1, static_cast<quint64>(ms / 1000)) + number(2, static_cast<quint64>(ms % 1000) * 1'000'000);
}

struct Home {
    QTemporaryDir dir;
    QString path = QFileInfo(dir.path()).canonicalFilePath();
    je::UsageFolders folders = je::UsageFolders::of(QProcessEnvironment(), path);
    QString file(const QString& name) const { return path + u'/' + name; }
    QList<je::UsageSource> sources() const { return je::findUsageSources(folders); }
    bool update(je::UsageLedger& ledger) const {
        return ledger.update(sources(), {}, {}, kGoOn, [](const je::UsageReport&) {});
    }
};

/// 模型 輸入/寫入快取/讀取快取/輸出 @資料夾 #對話 / model input/cache written/cache read/output @folder #conversation
QString text(const QList<je::UsageRow>& rows) {
    QStringList parts;
    for (const je::UsageRow& row : rows) {
        const je::UsageTotal& all = row.total;
        parts.append(QStringLiteral("%1 %2/%3/%4/%5 @%6 #%7").arg(row.model).arg(all.input).arg(all.cacheWrite).arg(all.cacheRead).arg(all.output).arg(row.folder, row.conversation));
    }
    parts.sort();
    return parts.join(u'\n');
}

double cost(const je::UsageLedger& ledger) {
    double all = 0;
    for (const je::UsageRow& row : ledger.report().rows) {
        all += row.total.cost;
    }
    return all;
}

QByteArray geminiReply(const QString& id, bool callsTool, int output = 30) {
    QJsonObject reply{{"id", id}, {"timestamp", kTime}, {"type", "gemini"}, {"content", "secret text"}, {"model", "gemini-3.8-flash"},
                      {"tokens", QJsonObject{{"input", 1000}, {"output", output}, {"cached", 400}, {"thoughts", 5}, {"tool", 7}, {"total", 1042}}}};
    if (callsTool) {
        reply.insert("toolCalls", QJsonArray{QJsonObject{{"name", "edit"}}});
    }
    return line(reply);
}

QByteArray geminiStart() {
    return line({{"sessionId", "0a1b2c3d-1111"}, {"projectHash", "x"}, {"startTime", kTime}, {"lastUpdated", kTime}});
}

QByteArray qwenReply(int total) {
    return line({{"uuid", "q1"}, {"parentUuid", QJsonValue()}, {"sessionId", "s-q"}, {"timestamp", kTime}, {"type", "assistant"}, {"cwd", "C:/work/shop"}, {"model", "qwen3.8-max"},
                 {"message", QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", "secret text"}}}}}},
                 {"usageMetadata", QJsonObject{{"promptTokenCount", 1000}, {"candidatesTokenCount", 50}, {"thoughtsTokenCount", 20}, {"cachedContentTokenCount", 300}, {"totalTokenCount", total}}}});
}

QByteArray copilotLog() {
    const auto event = [](const char* type, const QJsonObject& data) { return line({{"type", type}, {"data", data}, {"id", type}, {"timestamp", kTime}}); };
    const QJsonObject usage{{"model", "claude-sonnet-4.5"}, {"inputTokens", 900}, {"outputTokens", 40}, {"cacheReadTokens", 500}, {"cacheWriteTokens", 100}, {"reasoningTokens", 10},
                            {"copilotUsage", QJsonObject{{"totalNanoAiu", 2'500'000'000.0}}}};
    return event("session.start", {{"sessionId", "c-1"}, {"context", QJsonObject{{"cwd", "C:/work/shop"}}}}) + event("user.message", {{"content", "secret text"}})
           + event("session.usage_record", {{"usage", usage}}) + event("assistant.turn_end", {});
}

QByteArray piLog() {
    const auto reply = [](const char* id, const char* time, const char* reason) {
        return line({{"type", "message"}, {"id", id}, {"timestamp", time},
                     {"message", QJsonObject{{"role", "assistant"}, {"model", "claude-opus-5-6"}, {"stopReason", reason},
                                             {"usage", QJsonObject{{"input", 10}, {"output", 20}, {"cacheRead", 30}, {"cacheWrite", 40}, {"cost", QJsonObject{{"total", 0.5}}}}}}}});
    };
    // 比開頭那行早的是從別的對話抄來的 / What is older than the first line was copied from another conversation.
    return QByteArray(R"j({"type":"session","version":3,"id":"p-1","timestamp":"2026-12-20T09:00:00.000Z","cwd":"C:/work/shop"})j") + '\n' + reply("old", "2026-12-19T10:00:00.000Z", "stop")
           + reply("a", kTime, "stop") + reply("b", kTime, "toolUse");
}

QByteArray kimiLog() {
    const auto record = [](const char* scope) {
        return line({{"type", "usage.record"}, {"usageScope", scope}, {"model", "kimi-k3"}, {"time", kMs},
                     {"usage", QJsonObject{{"inputOther", 100}, {"output", 20}, {"inputCacheRead", 300}, {"inputCacheCreation", 0}}}});
    };
    return record("turn") + record("session") + record("turn");
}

QByteArray olderKimiLog() {
    const QJsonObject payload{{"message_id", "m1"}, {"token_usage", QJsonObject{{"input_other", 5}, {"output", 6}, {"input_cache_read", 7}, {"input_cache_creation", 8}}}};
    const QByteArray update = line({{"timestamp", kMs / 1000.0}, {"message", QJsonObject{{"type", "StatusUpdate"}, {"payload", payload}}}});
    return update + update;
}

}  // namespace

class TestAgentLogs : public QObject {
    Q_OBJECT

private slots:
    void linesAreRead_data() {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<QString>("rows");
        QTest::addColumn<int>("phase");
        constexpr int kNone = -1;
        const auto phase = [](Phase each) { return static_cast<int>(each); };
        // 同一則寫兩次：先有內容，後補工具 / The same message written twice: first its content, then with its tools.
        QTest::newRow("Gemini CLI") << ".gemini/tmp/shop/chats/session-2026-12-20T10-00-0a1b2c3d.jsonl" << geminiStart() + geminiReply("m1", false) + geminiReply("m1", true)
                                    << "gemini-3.8-flash 607/0/400/35 @C:/work/shop #0a1b2c3d" << phase(Phase::Working);
        QTest::newRow("Gemini CLI sub-agent") << ".gemini/tmp/shop/chats/0a1b2c3d-1111/x.jsonl" << geminiStart() + geminiReply("m1", false)
                                              << "gemini-3.8-flash 607/0/400/35 @C:/work/shop #0a1b2c3d" << phase(Phase::Done);
        QTest::newRow("Gemini CLI, older") << ".gemini/tmp/shop/chats/session-2026-12-20T10-00-0a1b2c3d.json"
                                           << QJsonDocument(QJsonObject{{"sessionId", "0a1b2c3d-1111"}, {"messages", QJsonArray{QJsonDocument::fromJson(geminiReply("m1", false)).object()}}}).toJson()
                                           << "gemini-3.8-flash 607/0/400/35 @C:/work/shop #0a1b2c3d" << phase(Phase::Done);
        QTest::newRow("Qwen Code") << ".qwen/projects/shop/chats/s-q.jsonl" << qwenReply(1070) << "qwen3.8-max 700/0/300/70 @C:/work/shop #s-q" << phase(Phase::Done);
        QTest::newRow("Qwen Code, thoughts included") << ".qwen/projects/shop/chats/s-q.jsonl" << qwenReply(1050) << "qwen3.8-max 700/0/300/50 @C:/work/shop #s-q" << phase(Phase::Done);
        QTest::newRow("Copilot CLI") << ".copilot/session-state/c-1/events.jsonl" << copilotLog() << "claude-sonnet-4.5 300/100/500/40 @C:/work/shop #c-1" << phase(Phase::Done);
        QTest::newRow("Pi") << ".pi/agent/sessions/--C--work-shop--/2026-12-20T09-00-00_p-1.jsonl" << piLog() << "claude-opus-5-6 20/80/60/40 @C:/work/shop #p-1" << phase(Phase::Working);
        QTest::newRow("Kimi CLI") << ".kimi-code/sessions/shop-1/k-1/agents/main/wire.jsonl" << kimiLog() << "kimi-k3 200/0/600/40 @C:/work/shop #k-1" << kNone;
        QTest::newRow("Kimi CLI, older") << ".kimi/sessions/6f96c9539c209308c3c6c26a33e17395/k-2/wire.jsonl" << olderKimiLog() << " 5/8/7/6 @C:/work/shop #k-2" << kNone;
        QTest::newRow("Droid") << ".factory/sessions/-C-work-shop/d-1.settings.json"
                               << line({{"model", "claude-opus-5-6"}, {"tokenUsage", QJsonObject{{"inputTokens", 1}, {"outputTokens", 2}, {"cacheCreationTokens", 3}, {"cacheReadTokens", 4}, {"thinkingTokens", 5}}}})
                               << "claude-opus-5-6 1/3/4/7 @ #d-1" << kNone;
    }
    void linesAreRead() {
        QFETCH(QString, file);
        QFETCH(QByteArray, content);
        QFETCH(int, phase);
        Home home;
        write(home.file(".gemini/tmp/shop/.project_root"), "C:/work/shop\n");
        write(home.file(".kimi-code/workspaces.json"), line({{"workspaces", QJsonObject{{"shop-1", QJsonObject{{"root", "C:/work/shop"}}}}}}));
        write(home.file(".kimi/kimi.json"), line({{"work_dirs", QJsonArray{QJsonObject{{"path", "C:/work/shop"}}}}}));
        write(home.file(file), content);
        QCOMPARE(home.sources().size(), 1);
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        QTEST(text(ledger.report().rows), "rows");
        // 再看一次不會重複 / Looking again counts nothing twice.
        QVERIFY(!home.update(ledger));
        const QString saved = home.file("ledger.json");
        QVERIFY(ledger.save(saved));
        je::UsageLedger again = je::UsageLedger::load(saved);
        QTEST(text(again.report().rows), "rows");
        QFile output(saved);
        QVERIFY(output.open(QIODevice::ReadOnly) && !output.readAll().contains("secret"));
        const je::UsageSource source = home.sources().first();
        const QList<je::LogHead> heads = je::readHeads(source);
        QCOMPARE(heads.size(), 1);
        QCOMPARE(heads.first().conversation, ledger.report().rows.first().conversation);
        QCOMPARE(heads.first().folder, ledger.report().rows.first().folder);
        const je::LogPhase state = je::phaseOf(source, heads.first().conversation);
        QCOMPARE(state.phase ? static_cast<int>(*state.phase) : -1, phase);
    }

    void theAgentsOwnCostComesFirst() {
        Home home;
        write(home.file(".copilot/session-state/c-1/events.jsonl"), copilotLog());
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        QVERIFY(std::abs(cost(ledger) - 0.025) < 1e-9);
        write(home.file(".pi/agent/sessions/x/2026_p-1.jsonl"), piLog());
        QVERIFY(home.update(ledger));
        QVERIFY(std::abs(cost(ledger) - 1.025) < 1e-9);
    }

    /// 對話刪掉之後，前天以前的數字還在，不會重複 / After a conversation was deleted its older numbers stay, and nothing counts twice.
    void deletedConversationsKeepTheirNumbers() {
        if (!je::SqliteReader::isAvailable()) {
            QSKIP("This system has no SQLite");
        }
        Home home;
        const auto add = [](const QByteArray& id, qint64 ms) {
            const QJsonObject data{{"role", "assistant"}, {"modelID", "claude-opus-5-6"}, {"time", QJsonObject{{"created", ms}}}, {"tokens", QJsonObject{{"output", 10}}}};
            return QByteArray("INSERT INTO session VALUES('" + id + "',NULL,'C:/work/shop'); INSERT INTO message VALUES('" + id + "'," + QByteArray::number(ms) + ',' + quoted(data) + ");");
        };
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        Writer writer(home.file(".local/share/kilo/kilo.db"));
        QVERIFY(writer.run("CREATE TABLE session(id TEXT, parent_id TEXT, directory TEXT); CREATE TABLE message(session_id TEXT, time_created INTEGER, data TEXT);"
                           + add("old", kMs - 40 * 86'400'000LL) + add("new", now)));
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        QCOMPARE(ledger.report().rows.size(), 2);
        QCOMPARE(ledger.report().rows.first().agent, QString("Kilo CLI"));
        QVERIFY(writer.run("DELETE FROM session WHERE id = 'old'; DELETE FROM message WHERE session_id = 'old'; CREATE TABLE grown(x);" + add("newer", now)));
        QVERIFY(home.update(ledger));
        qint64 output = 0;
        for (const je::UsageRow& row : ledger.report().rows) {
            output += row.total.output;
        }
        // 同一毫秒、同樣的量視為同一則，所以 newer 不算 / newer has the same moment and counts, so it is taken for the same message.
        QCOMPARE(output, 20);
        QVERIFY(text(ledger.report().rows).contains("#old"));
    }

    void aRewrittenLogCountsOnce() {
        Home home;
        const QString name = home.file(".gemini/tmp/shop/chats/session-2026-12-20T10-00-0a1b2c3d.json");
        write(name, "{}");
        write(name + 'l', geminiStart() + geminiReply("m1", false));
        QCOMPARE(home.sources().size(), 1);
        QVERIFY(home.sources().first().path.endsWith(".jsonl"));
    }

    void runningTotalsAddOnlyWhatIsNew() {
        Home home;
        const QString name = home.file(".factory/sessions/x/d-1.settings.json");
        const auto usage = [](int output, const char* model) {
            return line({{"model", model}, {"tokenUsage", QJsonObject{{"inputTokens", 100}, {"outputTokens", output}}}});
        };
        je::UsageLedger ledger;
        write(name, usage(10, "claude-opus-5-6"));
        QVERIFY(home.update(ledger));
        write(name, usage(2500, "claude-haiku-4-5"));
        QVERIFY(home.update(ledger));
        QCOMPARE(text(ledger.report().rows), QString("claude-haiku-4-5 0/0/0/2490 @ #d-1\nclaude-opus-5-6 100/0/0/10 @ #d-1"));
        // 寫到一半時讀不懂，數字留著，下次再看 / Caught halfway it cannot be read. The numbers stay, and it is looked at again.
        write(name, "{\"model\":");
        QVERIFY(!home.update(ledger));
        QCOMPARE(ledger.report().rows.size(), 2);
    }

    void antigravityIsRead() {
        if (!je::SqliteReader::isAvailable()) {
            QSKIP("This system has no SQLite");
        }
        Home home;
        const QString folder = ".gemini/antigravity-cli/";
        const auto conversation = [&](const QString& id, int lastStatus) {
            Writer writer(home.file(folder + "conversations/" + id + ".db"));
            const auto request = [](const QByteArray& model, int output) {
                // 其他欄位混在前後，解析時要能跳過 / Other fields come before and after, which have to be skipped.
                const QByteArray usage = number(1, 1234) + number(2, 1000) + number(3, output) + number(4, 50) + number(5, 4000) + number(9, 5) + bytes(11, "r1");
                return hex(bytes(1, bytes(2, "secret text") + varint(3 << 3 | 1) + QByteArray(8, 'x') + bytes(4, usage) + (model.isEmpty() ? QByteArray() : bytes(19, model)) + bytes(21, "Gemini 3.8 Flash")));
            };
            const auto step = [](int index, int type, int status, const QByteArray& origin) {
                return QByteArray("INSERT INTO steps VALUES(") + QByteArray::number(index) + ',' + QByteArray::number(type) + ',' + QByteArray::number(status) + ','
                       + hex(bytes(1, protoTime(kMs)) + origin) + ");";
            };
            const QByteArray folderUri = QUrl::fromLocalFile(home.path + "/my shop").toEncoded();
            return writer.run("CREATE TABLE trajectory_metadata_blob(id TEXT, data BLOB); CREATE TABLE gen_metadata(idx INTEGER, data BLOB, size INTEGER);"
                              "CREATE TABLE steps(idx INTEGER, step_type INTEGER, status INTEGER, metadata BLOB);")
                   && writer.run("INSERT INTO trajectory_metadata_blob VALUES('main'," + hex(bytes(1, bytes(1, folderUri)) + bytes(2, protoTime(kMs - 86'400'000))) + ");")
                   && writer.run("INSERT INTO gen_metadata VALUES(0," + request("gemini-3.8-flash", 20) + ",0),(1," + request({}, 30) + ",0);")
                   && writer.run(step(0, 14, 3, {}) + step(1, 15, 3, bytes(20, bytes(1, "x"))) + step(2, 15, lastStatus, bytes(20, number(3, 1))));
        };
        QVERIFY(conversation("top", 3));
        QVERIFY(conversation("below", 9));
        {
            Writer writer(home.file(folder + "conversation_summaries.db"));
            QVERIFY(writer.run("CREATE TABLE conversation_summaries(conversation_id TEXT, title TEXT, parent_conversation_id TEXT, spawner_conversation_id TEXT);"
                               "INSERT INTO conversation_summaries VALUES('top','Fix the total','',''),('below','Look around','','top');"));
        }
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        const QString each = QStringLiteral("gemini-3.8-flash 2000/100/8000/50 @%1/my shop #top").arg(home.path);
        QCOMPARE(text(ledger.report().rows), each + '\n' + each);
        QCOMPARE(ledger.report().rows.first().day, QDateTime::fromMSecsSinceEpoch(kMs).date());
        for (const je::UsageSource& source : home.sources()) {
            const bool isTop = source.path.endsWith("top.db");
            const je::LogHead head = je::readHeads(source).value(0);
            QCOMPARE(head.isChild, !isTop);
            QCOMPARE(head.title, isTop ? QString("Fix the total") : QString("Look around"));
            QCOMPARE(head.folder, home.path + "/my shop");
            // 剛寫完的還不算結束 / One that was just written to does not count as finished yet.
            je::UsageSource settled = source;
            settled.modified -= 60'000;
            QVERIFY(je::phaseOf(source, head.conversation).phase == (isTop ? Phase::Working : Phase::Waiting));
            QVERIFY(je::phaseOf(settled, head.conversation).phase == (isTop ? Phase::Done : Phase::Waiting));
        }
    }

    void openCodeIsRead() {
        if (!je::SqliteReader::isAvailable()) {
            QSKIP("This system has no SQLite");
        }
        Home home;
        const auto reply = [](qint64 created, double cost, const QJsonObject& more) {
            QJsonObject data{{"cost", cost}, {"time", QJsonObject{{"created", created}, {"completed", created + 500}}}, {"finish", "stop"},
                             {"tokens", QJsonObject{{"input", 10}, {"output", 20}, {"reasoning", 5}, {"cache", QJsonObject{{"read", 300}, {"write", 40}}}}}};
            for (auto it = more.begin(); it != more.end(); ++it) {
                data.insert(it.key(), it.value());
            }
            return quoted(data);
        };
        const QJsonObject older{{"role", "assistant"}, {"modelID", "claude-opus-5-6"}, {"providerID", "anthropic"}};
        const QJsonObject newer{{"model", QJsonObject{{"id", "claude-opus-5-6"}, {"providerID", "anthropic"}}}};
        const QByteArray at = QByteArray::number(kMs);
        const QByteArray later = QByteArray::number(kMs + 1000);
        Writer writer(home.file(".local/share/opencode/opencode.db"));
        QVERIFY(writer.run("PRAGMA journal_mode=WAL; CREATE TABLE session(id TEXT, parent_id TEXT, directory TEXT, title TEXT, time_updated INTEGER);"
                           "CREATE TABLE message(id TEXT, session_id TEXT, time_created INTEGER, data TEXT);"
                           "INSERT INTO session VALUES('ses_1',NULL,'C:/work/shop','Fix the total'," + at + "),('ses_2','ses_1','C:/work/shop','Look around'," + at + ");"
                           "INSERT INTO message VALUES('m0','ses_1'," + at + ",'{\"role\":\"user\"}'),('m1','ses_1'," + at + ',' + reply(kMs, 0.25, older) + "),"
                           "('m2','ses_2'," + later + ',' + reply(kMs + 1000, 0, older) + ");"));
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        // 第二則沒有花費，照定價估 / The second has no cost, so its price is estimated.
        QCOMPARE(text(ledger.report().rows), QString("claude-opus-5-6 20/80/600/50 @C:/work/shop #ses_1"));
        const double estimate = (10 * 4 + 40 * 5 + 300 * 0.2 + 25 * 20) / 1e6;
        QVERIFY(std::abs(cost(ledger) - 0.25 - estimate) < 1e-9);
        je::UsageSource source = home.sources().first();
        QCOMPARE(je::readHeads(source).size(), 2);
        QVERIFY(je::phaseOf(source, "ses_1").phase == Phase::Done);
        // 升級後抄到新的資料表，再加一則 / After an upgrade they are copied to new tables, and one more follows.
        QVERIFY(writer.run("CREATE TABLE session_v2(id TEXT, parent_id TEXT, directory TEXT, title TEXT, time_updated INTEGER, time_busy INTEGER, time_idle INTEGER);"
                           "CREATE TABLE session_message(id TEXT, session_id TEXT, type TEXT, seq INTEGER, time_created INTEGER, data TEXT);"
                           "INSERT INTO session_v2 VALUES('ses_1',NULL,'C:/work/shop','Fix the total'," + later + "," + later + "," + at + ");"
                           "INSERT INTO session_message VALUES('n1','ses_1','assistant',1," + at + ',' + reply(kMs, 0.25, newer) + "),"
                           "('n2','ses_1','assistant',2," + later + ',' + reply(kMs + 9000, 0.25, newer) + ");"));
        je::UsageLedger again;
        QVERIFY(home.update(again));
        QCOMPARE(text(again.report().rows), QString("claude-opus-5-6 30/120/900/75 @C:/work/shop #ses_1"));
        source = home.sources().first();
        QVERIFY(je::phaseOf(source, "ses_1").phase == Phase::Working);
        QVERIFY(writer.run("UPDATE session_v2 SET time_idle = time_busy + 1;"));
        QVERIFY(je::phaseOf(source, "ses_1").phase == Phase::Done);
    }

    void gooseAndCrushAreRead() {
        if (!je::SqliteReader::isAvailable()) {
            QSKIP("This system has no SQLite");
        }
        Home home;
        const QByteArray seconds = QByteArray::number(kMs / 1000);
        Writer goose(home.file(".local/share/goose/sessions/sessions.db"));
        QVERIFY(goose.run("CREATE TABLE sessions(id TEXT, name TEXT, description TEXT, working_dir TEXT, created_at TIMESTAMP, updated_at TIMESTAMP, model_config_json TEXT, parent_session_id TEXT,"
                          "accumulated_input_tokens INTEGER, accumulated_output_tokens INTEGER);"
                          "INSERT INTO sessions VALUES('g-1','Fix the total','','C:/work/shop','2026-12-19 10:00:00','2026-12-20 10:00:00','{\"model_name\":\"claude-opus-5-6\"}',NULL,700,70);"));
        je::UsageLedger ledger;
        QVERIFY(home.update(ledger));
        QCOMPARE(text(ledger.report().rows), QString("claude-opus-5-6 700/0/0/70 @C:/work/shop #g-1"));
        QVERIFY(goose.run("CREATE TABLE usage_ledger(id INTEGER PRIMARY KEY, session_id TEXT, created_timestamp INTEGER, model TEXT, input_tokens INTEGER, output_tokens INTEGER,"
                          "cache_read_tokens INTEGER, cache_write_tokens INTEGER, cost REAL, cost_source TEXT);"
                          "INSERT INTO usage_ledger VALUES(1,'g-1'," + QByteArray::number(kMs / 1000 + 86400) + ",NULL,700,70,0,0,NULL,'carried_forward'),"
                          "(2,'g-1'," + seconds + ",'claude-haiku-4-5',100,10,60,20,0.5,'provider');"));
        je::UsageLedger again;
        QVERIFY(home.update(again));
        QCOMPARE(text(again.report().rows), QString("claude-haiku-4-5 20/20/60/10 @C:/work/shop #g-1\nclaude-opus-5-6 700/0/0/70 @C:/work/shop #g-1"));

        Writer crush(home.file("shop/.crush/crush.db"));
        QVERIFY(crush.run("CREATE TABLE sessions(id TEXT, parent_session_id TEXT, title TEXT, cost REAL, prompt_tokens INTEGER, updated_at INTEGER);"
                          "CREATE TABLE messages(session_id TEXT, model TEXT, created_at INTEGER);"
                          "INSERT INTO sessions VALUES('u-1',NULL,'Fix the total',1.5,9," + seconds + "),('u-2','u-1','Look around',0.5,9," + seconds + ");"
                          "INSERT INTO messages VALUES('u-1','claude-opus-5-6',1);"));
        write(home.file(".local/share/crush/projects.json"), line({{"projects", QJsonArray{QJsonObject{{"path", home.file("shop")}, {"data_dir", ".crush"}}}}}));
        je::UsageLedger third;
        QList<je::UsageSource> sources = je::findUsageSources(home.folders, je::kCrush);
        QCOMPARE(sources.size(), 1);
        QVERIFY(third.update(sources, {}, {}, kGoOn, [](const je::UsageReport&) {}));
        QVERIFY(std::abs(cost(third) - 1.5) < 1e-9);
        QCOMPARE(third.report().rows.first().conversation, QString("u-1"));
        QCOMPARE(third.report().rows.first().folder, home.file("shop"));
        QVERIFY(crush.run("UPDATE sessions SET cost = 2.0 WHERE id = 'u-1'; CREATE TABLE more(x); INSERT INTO more VALUES(1);"));
        sources = je::findUsageSources(home.folders, je::kCrush);
        QVERIFY(third.update(sources, {}, {}, kGoOn, [](const je::UsageReport&) {}));
        QVERIFY(std::abs(cost(third) - 2.0) < 1e-9);
    }

    /// 代理正在寫的時候也能讀，而且不會擋到它 / It can be read while the agent writes, and never holds the agent up.
    void readingNeverBlocksTheAgent() {
        if (!je::SqliteReader::isAvailable()) {
            QSKIP("This system has no SQLite");
        }
        Home home;
        const QString path = home.file("a b#c.db");
        Writer writer(path);
        QVERIFY(writer.run("CREATE TABLE t(x INTEGER, y TEXT); INSERT INTO t VALUES(1,'one'),(2,NULL); BEGIN EXCLUSIVE; INSERT INTO t VALUES(3,'three');"));
        const je::SqliteReader reader(path);
        QStringList seen;
        QVERIFY(reader.query("SELECT x, y FROM t WHERE x >= ?1 AND COALESCE(y, 'none') <> ?2", {1, QString("none")}, [&](const je::SqliteReader::Row& row) {
            seen.append(QString::number(row.integer(0)) + row.text(1));
            QVERIFY(writer.run("INSERT INTO t VALUES(4,'four')"));
        }));
        QCOMPARE(seen, QStringList{"1one"});
        QVERIFY(writer.run("COMMIT"));
        QVERIFY(!reader.query("SELECT z FROM t", {}, [](const je::SqliteReader::Row&) {}));
        QVERIFY(!je::SqliteReader(home.file("missing.db")).query("SELECT 1", {}, [](const je::SqliteReader::Row&) {}));
        QVERIFY(!QFileInfo::exists(home.file("missing.db")));
        write(home.file("broken.db"), "not a database at all, just some text that is long enough");
        QVERIFY(!je::SqliteReader(home.file("broken.db")).query("SELECT * FROM t", {}, [](const je::SqliteReader::Row&) {}));
    }
};

QTEST_GUILESS_MAIN(TestAgentLogs)
#include "test_agent_logs.moc"
