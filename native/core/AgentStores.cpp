#include "core/AgentStores.h"

#include "core/SqliteReader.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QTimeZone>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <limits>
#include <utility>

namespace je {

namespace {

using Phase = AgentSession::Phase;
using Row = SqliteReader::Row;

constexpr qint64 kMsPerSecond = 1000;
constexpr qint64 kNsPerMs = 1'000'000;
// 比這大的是毫秒，不是秒 / Anything larger is milliseconds rather than seconds.
constexpr qint64 kMaxSeconds = 100'000'000'000;
constexpr int kMaxDepth = 32;
// 這麼久沒有再寫，才相信最後一步真的是結尾 / Only after this long without writing is the last step believed to be the end.
constexpr qint64 kSettledMs = 10000;

/// protobuf 的一個欄位：整數，或一段內容 / One field of a protobuf message: a number or a piece of content.
struct ProtoValue {
    quint64 number = 0;
    QByteArrayView bytes;
};

bool readVarint(QByteArrayView& rest, quint64& value) {
    constexpr int kBitsPerByte = 7;
    constexpr int kBits = 64;
    constexpr quint8 kMore = 0x80;
    value = 0;
    for (int shift = 0; shift < kBits && !rest.isEmpty(); shift += kBitsPerByte) {
        const quint8 byte = static_cast<quint8>(rest.front());
        rest = rest.sliced(1);
        value |= static_cast<quint64>(byte & (kMore - 1)) << shift;
        if (byte < kMore) {
            return true;
        }
    }
    return false;
}

/// 第一個編號是 wanted 的欄位；沒有或內容不完整時是空的 / The first field with this number, empty when it is missing or the content is broken.
ProtoValue protoField(QByteArrayView message, quint64 wanted) {
    enum Wire { Varint = 0, Fixed64 = 1, Bytes = 2, Fixed32 = 5 };
    constexpr quint64 kWireMask = 7;
    constexpr int kWireBits = 3;
    quint64 key = 0;
    while (readVarint(message, key)) {
        ProtoValue value;
        quint64 length = 0;
        switch (key & kWireMask) {
            case Varint:
                if (!readVarint(message, value.number)) {
                    return {};
                }
                break;
            case Fixed64:
                length = sizeof(quint64);
                break;
            case Bytes:
                if (!readVarint(message, length)) {
                    return {};
                }
                break;
            case Fixed32:
                length = sizeof(quint32);
                break;
            default:
                return {};
        }
        if (length > static_cast<quint64>(message.size())) {
            return {};
        }
        value.bytes = message.first(static_cast<qsizetype>(length));
        message = message.sliced(static_cast<qsizetype>(length));
        if (key >> kWireBits == wanted) {
            return value;
        }
    }
    return {};
}

qint64 protoCount(QByteArrayView message, quint64 field) {
    return static_cast<qint64>(std::min<quint64>(protoField(message, field).number, std::numeric_limits<qint32>::max()));
}

/// protobuf 的時間：秒與奈秒 / A protobuf timestamp: seconds and nanoseconds.
qint64 protoMs(QByteArrayView time) {
    return static_cast<qint64>(protoField(time, 1).number) * kMsPerSecond + static_cast<qint64>(protoField(time, 2).number) / kNsPerMs;
}

QDateTime toTime(qint64 value) {
    return QDateTime::fromMSecsSinceEpoch(value > kMaxSeconds ? value : value * kMsPerSecond, QTimeZone::UTC);
}

/// 依序試，直到有一個和這個版本的資料表相符 / Tries them in turn until one fits the tables of this version.
bool queryFirst(const SqliteReader& database, std::initializer_list<const char*> queries, const QList<QVariant>& values, const std::function<void(const Row&)>& use) {
    return std::any_of(queries.begin(), queries.end(), [&](const char* sql) { return database.query(sql, values, use); });
}

QString rootOf(QString conversation, const QHash<QString, QString>& parents) {
    // 壞掉的資料可能形成迴圈 / Broken data could form a loop.
    for (int depth = 0; depth < kMaxDepth && !parents.value(conversation).isEmpty(); ++depth) {
        conversation = parents.value(conversation);
    }
    return conversation;
}

// ── Antigravity：每段對話一個資料庫，內容是 protobuf / one database per conversation, holding protobuf ──

struct AntigravityFacts {
    QString folder;
    qint64 created = 0;
};

AntigravityFacts antigravityFacts(const SqliteReader& database) {
    AntigravityFacts facts;
    database.query("SELECT data FROM trajectory_metadata_blob LIMIT 1", {}, [&facts](const Row& row) {
        const QByteArray data = row.blob(0);
        const QUrl folder(QString::fromUtf8(protoField(protoField(data, 1).bytes, 1).bytes));
        facts.folder = folder.isLocalFile() ? QDir::cleanPath(folder.toLocalFile()) : QString();
        facts.created = protoMs(protoField(data, 2).bytes);
    });
    return facts;
}

/// 每次請求是什麼時候；時間記在它產生的步驟上 / When each request was made, which the steps that came from it tell.
QHash<qint64, qint64> antigravityTimes(const SqliteReader& database) {
    QHash<qint64, qint64> times;
    database.query("SELECT metadata FROM steps ORDER BY idx", {}, [&times](const Row& row) {
        const QByteArray metadata = row.blob(0);
        const QByteArrayView origin = protoField(metadata, 20).bytes;
        const qint64 ms = protoMs(protoField(metadata, 1).bytes);
        // 第 0 次請求的編號依慣例省略不寫 / By convention the number of request 0 is left out.
        if (!origin.isEmpty() && ms > 0 && !times.contains(protoCount(origin, 3))) {
            times.insert(protoCount(origin, 3), ms);
        }
    });
    return times;
}

bool antigravityUses(const UsageSource& source, const SqliteReader& database, const QDateTime& from, QList<LoggedUse>& uses) {
    const AntigravityFacts facts = antigravityFacts(database);
    const QHash<qint64, qint64> times = antigravityTimes(database);
    QHash<QString, QString> modelOf;
    QStringList labels;
    qint64 last = facts.created > 0 ? facts.created : source.modified;
    const bool ok = database.query("SELECT idx, data FROM gen_metadata ORDER BY idx", {}, [&](const Row& row) {
        const QByteArray data = row.blob(1);
        const QByteArrayView request = protoField(data, 1).bytes;
        const QByteArrayView usage = protoField(request, 4).bytes;
        LoggedUse use;
        use.tokens.input = protoCount(usage, 2);
        use.tokens.output = protoCount(usage, 3);
        use.tokens.cacheWrite = protoCount(usage, 4);
        use.tokens.cacheRead = protoCount(usage, 5);
        last = times.value(row.integer(0), last);
        use.time = toTime(last);
        use.model = QString::fromUtf8(protoField(request, 19).bytes);
        use.folder = facts.folder;
        labels.append(QString::fromUtf8(protoField(request, 21).bytes));
        if (!use.model.isEmpty()) {
            modelOf.insert(labels.constLast(), use.model);
        }
        uses.append(use);
    });
    // 有些只寫了顯示的名稱 / Some carry only the name that is shown.
    for (qsizetype i = 0; i < uses.size(); ++i) {
        uses[i].model = uses.at(i).model.isEmpty() ? modelOf.value(labels.at(i), labels.at(i)) : uses.at(i).model;
    }
    uses.removeIf([&from](const LoggedUse& use) { return use.tokens.total() == 0 || (from.isValid() && use.time < from); });
    return ok;
}

QString antigravitySummaries(const QString& folder) {
    return folder + QStringLiteral("/conversation_summaries.db");
}

LogPhase antigravityPhase(const UsageSource& source, const SqliteReader& database) {
    // 數字是 Antigravity 自己的列舉 / The numbers are Antigravity's own enumeration.
    enum Status { Pending = 1, Running = 2, Generating = 8, Waiting = 9, Queued = 11 };
    constexpr qint64 kUserInput = 14;
    const QDateTime written = toTime(source.modified);
    LogPhase phase{Phase::Done, written};
    bool isLast = true;
    const bool ok = database.query("SELECT step_type, status FROM steps ORDER BY idx DESC LIMIT 50", {}, [&](const Row& row) {
        const qint64 status = row.integer(1);
        if (status == Waiting) {
            phase.phase = Phase::Waiting;
        } else if (isLast && (status == Pending || status == Running || status == Generating || status == Queued || row.integer(0) == kUserInput)) {
            phase.phase = Phase::Working;
        }
        isLast = false;
    });
    if (phase.phase == Phase::Done && written.msecsTo(QDateTime::currentDateTimeUtc()) < kSettledMs) {
        phase.phase = Phase::Working;
    }
    return ok ? phase : LogPhase{};
}

QList<LogHead> antigravityHead(const UsageSource& source, const SqliteReader& database) {
    const QString own = QFileInfo(source.path).completeBaseName();
    LogHead head{own, antigravityFacts(database).folder, {}, source.conversation != own, source.modified};
    const SqliteReader summaries(antigravitySummaries(QFileInfo(source.path).dir().path() + QStringLiteral("/..")));
    summaries.query("SELECT title FROM conversation_summaries WHERE conversation_id = ?1", {own}, [&head](const Row& row) { head.title = row.text(0).simplified(); });
    return {head};
}

// ── OpenCode 與 Kilo / OpenCode and Kilo ──

LoggedUse openCodeUse(const QJsonObject& data, qint64 created) {
    const QJsonObject tokens = data.value("tokens").toObject();
    const QJsonObject cache = tokens.value("cache").toObject();
    const auto count = [](const QJsonObject& from, const char* name) { return std::max<qint64>(from.value(QLatin1StringView(name)).toInteger(), 0); };
    LoggedUse use;
    use.tokens.input = count(tokens, "input");
    // 推理另外列，不在回答裡 / The reasoning is listed apart from the answer.
    use.tokens.output = count(tokens, "output") + count(tokens, "reasoning");
    use.tokens.cacheRead = count(cache, "read");
    use.tokens.cacheWrite = count(cache, "write");
    use.time = toTime(data.value("time").toObject().value("created").toInteger(created));
    use.model = data.value("modelID").toString(data.value("model").toObject().value("id").toString());
    // 訂閱方案的花費記成 0，照定價估 / A subscription is recorded as costing 0, so its price is estimated.
    if (const double cost = data.value("cost").toDouble(); cost > 0) {
        use.cost = cost;
    }
    return use;
}

bool openCodeUses(const SqliteReader& database, const QDateTime& from, QList<LoggedUse>& uses) {
    QHash<QString, QString> parents;
    QSet<QString> seen;
    for (const char* sql : {"SELECT id, parent_id FROM session_v2", "SELECT id, parent_id FROM session"}) {
        database.query(sql, {}, [&parents](const Row& row) { parents.insert(row.text(0), row.text(1)); });
    }
    const auto add = [&](const Row& row) {
        const QByteArray json = row.blob(2);
        const QJsonObject data = QJsonDocument::fromJson(json).object();
        if (!data.contains("tokens") || data.value("role").toString(QStringLiteral("assistant")) != u"assistant") {
            return;
        }
        LoggedUse use = openCodeUse(data, row.integer(1));
        // 升級時會抄一份到新的資料表，分支出去的對話也會抄一份；同一毫秒、同樣的量就是同一則
        // Upgrading copies them to a new table, and so does branching off. The same millisecond and the same counts mean the same message.
        const QString key = QStringLiteral("%1|%2|%3|%4").arg(use.time.toMSecsSinceEpoch()).arg(use.tokens.input).arg(use.tokens.output).arg(use.tokens.cacheRead);
        if ((use.tokens.total() == 0 && !use.cost) || seen.contains(key)) {
            return;
        }
        seen.insert(key);
        use.conversation = rootOf(row.text(0), parents);
        use.folder = QDir::cleanPath(row.text(3));
        uses.append(use);
    };
    const QList<QVariant> since{from.isValid() ? from.toMSecsSinceEpoch() : 0};
    const bool newer = queryFirst(database, {"SELECT m.session_id, m.time_created, m.data, s.directory FROM session_message m LEFT JOIN session_v2 s ON s.id = m.session_id "
                                             "WHERE m.time_created >= ?1 AND m.type = 'assistant'",
                                             "SELECT m.session_id, m.time_created, m.data, s.directory FROM session_message m LEFT JOIN session s ON s.id = m.session_id "
                                             "WHERE m.time_created >= ?1 AND m.type = 'assistant'"}, since, add);
    const bool older = queryFirst(database, {"SELECT m.session_id, m.time_created, m.data, s.directory FROM message m LEFT JOIN session s ON s.id = m.session_id WHERE m.time_created >= ?1",
                                             "SELECT m.session_id, m.time_created, m.data, s.directory FROM message m LEFT JOIN session_v2 s ON s.id = m.session_id WHERE m.time_created >= ?1"},
                                  since, add);
    return newer || older;
}

LogPhase openCodePhase(const SqliteReader& database, const QString& conversation) {
    LogPhase phase;
    // 新版直接記下什麼時候開始忙、什麼時候閒下來 / Newer versions write down when it became busy and when it became idle.
    database.query("SELECT COALESCE(time_busy, 0), COALESCE(time_idle, -1) FROM session_v2 WHERE id = ?1 AND (time_busy IS NOT NULL OR time_idle IS NOT NULL)", {conversation},
                   [&phase](const Row& row) {
                       const bool isBusy = row.integer(0) > row.integer(1);
                       phase = {isBusy ? Phase::Working : Phase::Done, toTime(isBusy ? row.integer(0) : row.integer(1))};
                   });
    if (phase.phase) {
        return phase;
    }
    queryFirst(database, {"SELECT data, time_created, type FROM session_message WHERE session_id = ?1 ORDER BY seq DESC LIMIT 1",
                          "SELECT data, time_created, '' FROM message WHERE session_id = ?1 ORDER BY time_created DESC, id DESC LIMIT 1"},
               {conversation}, [&phase](const Row& row) {
                   const QJsonObject data = QJsonDocument::fromJson(row.blob(0)).object();
                   const QJsonValue completed = data.value("time").toObject().value("completed");
                   const bool isAnswer = data.value("role").toString(row.text(2)) == u"assistant";
                   // 還有工具要執行時，後面會再接一則 / While tools are still to run, another message follows.
                   const bool isOver = isAnswer && completed.isDouble() && data.value("finish").toString() != u"tool-calls";
                   phase = {isOver ? Phase::Done : Phase::Working, toTime(completed.toInteger(row.integer(1)))};
               });
    return phase;
}

// ── Goose 與 Crush / Goose and Crush ──

bool gooseUses(const SqliteReader& database, const QDateTime& from, QList<LoggedUse>& uses) {
    const auto add = [&uses](const Row& row, bool isRunningTotal) {
        LoggedUse use{.id = {}, .time = toTime(row.integer(1)), .model = row.text(2), .tokens = {}};
        use.tokens.input = std::max<qint64>(row.integer(3), 0);
        use.tokens.output = std::max<qint64>(row.integer(4), 0);
        use.tokens.cacheRead = std::max<qint64>(row.integer(5), 0);
        use.tokens.cacheWrite = std::max<qint64>(row.integer(6), 0);
        // Goose 的輸入包含快取的部分 / Goose's input includes what came from the cache.
        if (use.tokens.cacheRead + use.tokens.cacheWrite <= use.tokens.input) {
            use.tokens.input -= use.tokens.cacheRead + use.tokens.cacheWrite;
        }
        if (row.real(7) > 0) {
            use.cost = row.real(7);
        }
        use.folder = QDir::cleanPath(row.text(8));
        use.conversation = row.text(0);
        use.isRunningTotal = isRunningTotal;
        if (use.tokens.total() > 0 || use.cost) {
            uses.append(use);
        }
    };
    // 升級時補記的一筆是更早用掉的，算在對話開始那天 / The entry added by an upgrade was used earlier, so it counts for the day the conversation began.
    const QList<QVariant> since{from.isValid() ? from.toSecsSinceEpoch() : 0};
    const bool hasLedger = queryFirst(
        database,
        {"SELECT * FROM (SELECT COALESCE(NULLIF(s.parent_session_id, ''), l.session_id), "
         "CASE WHEN l.cost_source = 'carried_forward' THEN CAST(strftime('%s', s.created_at) AS INTEGER) ELSE l.created_timestamp END AS at, "
         "COALESCE(l.model, json_extract(s.model_config_json, '$.model_name')), l.input_tokens, l.output_tokens, l.cache_read_tokens, l.cache_write_tokens, l.cost, s.working_dir "
         "FROM usage_ledger l JOIN sessions s ON s.id = l.session_id) WHERE at >= ?1",
         "SELECT l.session_id, l.created_timestamp, l.model, l.input_tokens, l.output_tokens, 0, 0, 0, s.working_dir "
         "FROM usage_ledger l JOIN sessions s ON s.id = l.session_id WHERE l.created_timestamp >= ?1"},
        since, [&add](const Row& row) { add(row, false); });
    return hasLedger || database.query("SELECT id, CAST(strftime('%s', updated_at) AS INTEGER), json_extract(model_config_json, '$.model_name'), accumulated_input_tokens, "
                                       "accumulated_output_tokens, 0, 0, 0, working_dir FROM sessions", {}, [&add](const Row& row) { add(row, true); });
}

bool crushUses(const UsageSource& source, const SqliteReader& database, QList<LoggedUse>& uses) {
    // 上層的花費已經包含子代理；token 只有最後一次請求的，加不起來，所以只看花費
    // The parent's cost includes its sub-agents. The tokens are only those of the last request and do not add up, so only the cost is used.
    const auto add = [&](const Row& row) {
        if (row.real(2) > 0) {
            uses.append({.id = {}, .time = toTime(row.integer(1)), .model = row.text(3), .tokens = {}, .cost = row.real(2), .folder = source.folder,
                         .conversation = row.text(0), .isRunningTotal = true});
        }
    };
    return queryFirst(database, {"SELECT s.id, s.updated_at, s.cost, (SELECT m.model FROM messages m WHERE m.session_id = s.id AND m.model <> '' ORDER BY m.created_at DESC LIMIT 1) "
                                 "FROM sessions s WHERE COALESCE(s.parent_session_id, '') = ''",
                                 "SELECT id, updated_at, cost, '' FROM sessions WHERE COALESCE(parent_session_id, '') = ''"}, {}, add);
}

}  // namespace

bool isDatabase(LogFormat format) {
    return format == LogFormat::Antigravity || format == LogFormat::OpenCode || format == LogFormat::Goose || format == LogFormat::Crush;
}

bool usesInDatabase(const UsageSource& source, const QDateTime& from, QList<LoggedUse>& uses) {
    const SqliteReader database(source.path);
    switch (logFormat(source.agent)) {
        case LogFormat::Antigravity:
            return antigravityUses(source, database, from, uses);
        case LogFormat::OpenCode:
            return openCodeUses(database, from, uses);
        case LogFormat::Goose:
            return gooseUses(database, from, uses);
        case LogFormat::Crush:
            return crushUses(source, database, uses);
        default:
            return false;
    }
}

QList<LogHead> conversationsInDatabase(const UsageSource& source) {
    const SqliteReader database(source.path);
    QList<LogHead> heads;
    const auto add = [&](const Row& row) {
        const QString folder = row.text(1).isEmpty() ? source.folder : QDir::cleanPath(row.text(1));
        heads.append({row.text(0), folder, row.text(3).simplified(), !row.text(2).isEmpty(), toTime(row.integer(4)).toMSecsSinceEpoch()});
    };
    switch (logFormat(source.agent)) {
        case LogFormat::Antigravity:
            return antigravityHead(source, database);
        case LogFormat::OpenCode:
            queryFirst(database, {"SELECT id, directory, parent_id, title, time_updated FROM session_v2 ORDER BY time_updated DESC LIMIT 50",
                                  "SELECT id, directory, parent_id, title, time_updated FROM session ORDER BY time_updated DESC LIMIT 50"}, {}, add);
            break;
        case LogFormat::Goose:
            queryFirst(database, {"SELECT id, working_dir, parent_session_id, name, CAST(strftime('%s', updated_at) AS INTEGER) FROM sessions ORDER BY updated_at DESC LIMIT 50",
                                  "SELECT id, working_dir, '', description, CAST(strftime('%s', updated_at) AS INTEGER) FROM sessions ORDER BY updated_at DESC LIMIT 50"}, {}, add);
            break;
        case LogFormat::Crush:
            database.query("SELECT id, '', parent_session_id, title, updated_at FROM sessions ORDER BY updated_at DESC LIMIT 50", {}, add);
            break;
        default:
            break;
    }
    return heads;
}

LogPhase phaseInDatabase(const UsageSource& source, const QString& conversation) {
    const LogFormat format = logFormat(source.agent);
    const SqliteReader database(source.path);
    return format == LogFormat::Antigravity ? antigravityPhase(source, database) : format == LogFormat::OpenCode ? openCodePhase(database, conversation) : LogPhase{};
}

QString antigravitySummariesOf(const UsageSource& source) {
    return antigravitySummaries(source.path.section(u'/', 0, -3));
}

QList<LogHead> antigravityConversations(const QString& path) {
    QList<LogHead> heads;
    const SqliteReader database(path);
    database.query("SELECT conversation_id, COALESCE(NULLIF(title, ''), preview), workspace_uris, last_modified_time FROM conversation_summaries "
                   "WHERE COALESCE(parent_conversation_id, '') = '' AND COALESCE(spawner_conversation_id, '') = ''", {}, [&heads](const Row& row) {
        const QUrl folder(QJsonDocument::fromJson(row.blob(2)).array().first().toString());
        const QString title = row.text(1).simplified();
        if (!title.isEmpty()) {
            heads.append({row.text(0), folder.isLocalFile() ? QDir::cleanPath(folder.toLocalFile()) : QString(), title, false,
                          QDateTime::fromString(row.text(3), Qt::ISODateWithMs).toMSecsSinceEpoch()});
        }
    });
    return heads;
}

void addAntigravityParents(QList<UsageSource>& sources) {
    QHash<QString, QHash<QString, QString>> known;
    for (UsageSource& source : sources) {
        if (source.agent != QLatin1StringView(kAntigravity)) {
            continue;
        }
        const QString folder = source.path.section(u'/', 0, -3);
        if (!known.contains(folder)) {
            QHash<QString, QString>& parents = known[folder];
            const SqliteReader database(antigravitySummaries(folder));
            queryFirst(database, {"SELECT conversation_id, COALESCE(NULLIF(parent_conversation_id, ''), spawner_conversation_id) FROM conversation_summaries",
                                  "SELECT conversation_id, parent_conversation_id FROM conversation_summaries"}, {}, [&parents](const Row& row) {
                if (!row.text(1).isEmpty() && row.text(1) != row.text(0)) {
                    parents.insert(row.text(0), row.text(1));
                }
            });
        }
        source.conversation = rootOf(source.conversation, known.value(folder));
    }
}

}  // namespace je
