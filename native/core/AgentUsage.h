#pragma once

#include "core/AgentLogs.h"

#include <QByteArrayView>
#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>

#include <atomic>
#include <functional>
#include <tuple>
#include <utility>

namespace je {

/// 加總後的用量 / Usage added up.
struct UsageTotal {
    qint64 input = 0;
    qint64 cacheWrite = 0;
    qint64 cacheRead = 0;
    qint64 output = 0;
    /// 依 API 定價估的美元，不含不認得的模型 / Estimated US dollars at API prices, without models of unknown price.
    double cost = 0;
    /// 其中沒有價格的 token / The tokens among them that have no price.
    qint64 unpriced = 0;

    qint64 tokens() const { return input + cacheWrite + cacheRead + output; }
    /// 有的代理只記花費 / Some agents record only the cost.
    bool isEmpty() const { return tokens() == 0 && cost <= 0; }
    UsageTotal& operator+=(const UsageTotal& other);
    UsageTotal& operator-=(const UsageTotal& other);
};

/// 某一天在某個資料夾用某個模型的量 / What one model used in one folder on one day.
struct UsageRow {
    QDate day;
    QString agent;
    QString model;
    QString folder;
    UsageTotal total;
    /// 屬於哪一段對話，子代理算在上層的對話裡 / The conversation it belongs to. Sub-agents count for the one that started them.
    QString conversation;
};

/// 訂閱方案的一個額度 / One limit of a subscription.
struct AgentLimit {
    QString agent;
    int windowMinutes = 0;
    double usedPercent = 0;
    QDateTime resetsAt;
    /// 代理什麼時候回報的 / When the agent reported it.
    QDateTime seen;
};

/// 一個紀錄檔讀到哪裡、加總到多少。只留數字、模型名稱、日期與資料夾，不留對話內容。
/// How far a log was read and what it adds up to. It keeps numbers, model names, days and the folder, never the conversation.
class UsageLog {
public:
    explicit UsageLog(QString agent = {}) : agent_(std::move(agent)) {}

    /// 從上次停下的地方接著讀；檔案變短表示重寫過，從頭讀 / Goes on where it stopped. A file that shrank was rewritten and is read again.
    /// @return 讀不到時是 false，舊的數字留著 / False when it cannot be read, in which case the old numbers stay.
    bool read(const UsageSource& source, const std::atomic_bool& cancelled, const std::function<void(qint64)>& progress);
    bool isUpToDate(const UsageSource& source) const { return size_ == source.size && modified_ == source.modified; }

    void addLine(QByteArrayView line);
    QList<UsageRow> rows() const;
    const QList<AgentLimit>& limits() const { return limits_; }

    QJsonObject save() const;
    static UsageLog load(const QJsonObject& json);

private:
    /// 日期、模型、資料夾、對話。後兩個只有一個檔案裝了很多段對話時才填 / The day, model, folder and conversation. The last two are filled in
    /// only where one file holds many conversations.
    using RowKey = std::tuple<qint64, QString, QString, QString>;
    struct Counted {
        QString id;
        RowKey row;
        UsageTotal total;
    };

    bool readWhole(const UsageSource& source);
    /// 同一個 id 再出現時取代先前的 / A use with the same id replaces the earlier one.
    void put(const QString& id, const RowKey& key, const UsageTotal& total);
    void add(const LoggedUse& use);
    UsageTotal countedFor(const QString& conversation) const;

    void addClaude(QByteArrayView line);
    void addCodex(QByteArrayView line);
    void addCodexCount(const QJsonObject& payload, const QDateTime& time);

    QString agent_;
    LogContext context_;
    QString conversation_;
    qint64 size_ = -1;
    qint64 modified_ = 0;
    qint64 offset_ = 0;
    /// 整個重看的，上次是哪一天看的 / The day it was last looked at, for those that are read whole.
    qint64 readDay_ = 0;
    /// Codex 到目前為止的總數；同一個總數可能再寫一次 / Codex's running total, which it may write again unchanged.
    qint64 lastTotal_ = 0;
    /// 一則回覆可能寫成好幾行，每行都帶著整則的用量
    /// One reply may be written as several lines, each with the usage of the whole reply.
    QList<Counted> recent_;
    QMap<RowKey, UsageTotal> rows_;
    QList<AgentLimit> limits_;
};

struct UsageReport {
    QList<UsageRow> rows;
    QList<AgentLimit> limits;
    /// 讀完了多少 / How much has been read.
    int percent = 100;
    bool finished = false;
};

/// 所有紀錄檔的總帳，存在設定資料夾，下次只讀新的部分。紀錄檔被代理清掉之後，數字仍然留著。
/// The accounts of every log, kept in the settings folder so that only new parts are read next time. The numbers stay after an agent has
/// deleted its logs.
class UsageLedger {
public:
    static UsageLedger load(const QString& path);
    bool save(const QString& path) const;

    /// 讀 since 之後動過的紀錄檔，以及 conversations 這些對話的全部紀錄，新的先讀；report 隨時回報目前的結果。會讀磁碟，只能在工作執行緒呼叫。
    /// Reads the logs touched after since and every log of these conversations, the newest first, and reports what it has so far. Reads the
    /// disk, so call it on a worker only.
    /// @return 有沒有讀到新的東西 / Whether anything new was read.
    bool update(QList<UsageSource> sources, const QDateTime& since, const QSet<QString>& conversations, const std::atomic_bool& cancelled,
                const std::function<void(const UsageReport&)>& report);
    UsageReport report() const;

private:
    QHash<QString, UsageLog> logs_;
};

enum class UsageGroup { Model, Project, Day, Agent };
struct UsageFilter {
    /// 無效的日期表示不限 / An invalid day means no limit.
    QDate from;
    /// 空的表示所有專案；底下的資料夾也算 / Empty for every project. Folders below it count as well.
    QString folder;
};
struct UsageLine {
    QString agent;
    /// 模型、資料夾、ISO 日期或代理 / The model, the folder, the ISO day or the agent.
    QString name;
    UsageTotal total;
};
/// 依模型與專案時用量多的在前，依日期時新的在前 / By model and project the largest comes first, by day the newest.
QList<UsageLine> summarizeUsage(const QList<UsageRow>& rows, const UsageFilter& filter, UsageGroup group);

/// 每一段對話到目前為止的總數 / What each conversation adds up to so far.
QHash<QString, UsageTotal> conversationTotals(const QList<UsageRow>& rows);

/// 「12.3 M」這樣的短寫法 / A short form such as "12.3 M".
QString shortCount(qint64 count);

/// Claude Code 交給狀態列指令的 JSON 裡有訂閱額度；記下來，沒有變就不寫。
/// Claude Code hands the subscription's limits to its status line command. This keeps them and writes nothing when they are the same.
inline constexpr char kClaudeLimitsFile[] = "claude-limits.json";
bool recordClaudeLimits(const QString& file, const QByteArray& statusLine);
QList<AgentLimit> readClaudeLimits(const QString& file);
/// 貼進 Claude Code 設定檔的 statusLine；原本的指令接在後面，照樣收到同一份資料。
/// The statusLine for Claude Code's settings. The command that was there follows and still receives the same data.
QJsonObject claudeStatusLine(const QString& helper, const QJsonObject& current);

}  // namespace je
