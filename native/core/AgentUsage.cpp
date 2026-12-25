#include "core/AgentUsage.h"

#include "core/ModelPrices.h"
#include "core/LaunchRequest.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>

namespace je {

namespace {

constexpr int kLedgerVersion = 2;
constexpr qsizetype kChunkBytes = 1024 * 1024;
// 帶著用量的行不會這麼長；這樣的行夾帶的是圖片或整個檔案 / No line with usage is this long. These carry images or whole files.
constexpr qsizetype kMaxLineBytes = 16 * 1024 * 1024;
// Codex 每一行的種類都寫在最前面 / Codex names the kind of each line at its start.
constexpr qsizetype kHeadBytes = 300;
constexpr int kRecentMessages = 8;
constexpr qint64 kReportMs = 1000;
constexpr int kPercent = 100;
constexpr int kFiveHours = 5 * 60;
constexpr int kSevenDays = 7 * 24 * 60;

QDateTime timeOf(const QJsonObject& line) {
    return QDateTime::fromString(line.value("timestamp").toString(), Qt::ISODateWithMs);
}

qint64 count(const QJsonObject& usage, const char* name) {
    return std::max<qint64>(usage.value(QLatin1StringView(name)).toInteger(), 0);
}

UsageTotal totalOf(const QString& model, const RequestTokens& tokens) {
    const std::optional<double> cost = costOf(model, tokens);
    return {tokens.input, tokens.cacheWrite + tokens.longCacheWrite, tokens.cacheRead, tokens.output, cost.value_or(0), cost ? 0 : tokens.total()};
}

RequestTokens claudeTokens(const QJsonObject& usage) {
    RequestTokens tokens;
    tokens.input = count(usage, "input_tokens");
    tokens.output = count(usage, "output_tokens");
    tokens.cacheRead = count(usage, "cache_read_input_tokens");
    tokens.longCacheWrite = count(usage.value("cache_creation").toObject(), "ephemeral_1h_input_tokens");
    tokens.cacheWrite = std::max<qint64>(count(usage, "cache_creation_input_tokens") - tokens.longCacheWrite, 0);
    tokens.searches = count(usage.value("server_tool_use").toObject(), "web_search_requests");
    tokens.fast = usage.value("speed").toString() == u"fast";
    tokens.usOnly = usage.value("inference_geo").toString() == u"us";
    return tokens;
}

/// 每讀完一行就呼叫 use；回傳最後一個完整的行之後的位置 / Calls use for every line and returns the place after the last complete one.
template <typename Use>
qint64 forEachLine(QFile& file, qint64 from, const std::atomic_bool& cancelled, const std::function<void(qint64)>& progress, Use use) {
    QByteArray chunk(kChunkBytes, Qt::Uninitialized);
    QByteArray pending;
    bool tooLong = false;
    qint64 position = from;
    qint64 complete = from;
    while (!cancelled) {
        const qint64 length = file.read(chunk.data(), chunk.size());
        if (length <= 0) {
            break;
        }
        const char* at = chunk.constData();
        const char* const end = at + length;
        while (const void* found = std::memchr(at, '\n', static_cast<std::size_t>(end - at))) {
            const char* const stop = static_cast<const char*>(found);
            if (!tooLong) {
                pending.isEmpty() ? use(QByteArrayView(at, stop)) : use(QByteArrayView(pending.append(at, stop - at)));
            }
            pending.clear();
            tooLong = false;
            at = stop + 1;
            complete = position + (at - chunk.constData());
        }
        tooLong = tooLong || pending.size() + (end - at) > kMaxLineBytes;
        tooLong ? pending.clear() : static_cast<void>(pending.append(at, end - at));
        position += length;
        progress(length);
    }
    return complete;
}

QJsonArray toJson(const UsageTotal& total) {
    return {total.input, total.cacheWrite, total.cacheRead, total.output, total.cost, total.unpriced};
}

UsageTotal totalFrom(const QJsonArray& json) {
    return {json.at(0).toInteger(), json.at(1).toInteger(), json.at(2).toInteger(), json.at(3).toInteger(), json.at(4).toDouble(), json.at(5).toInteger()};
}

QJsonObject toJson(const AgentLimit& limit) {
    return {{"agent", limit.agent}, {"minutes", limit.windowMinutes}, {"used", limit.usedPercent},
            {"resets", limit.resetsAt.toSecsSinceEpoch()}, {"seen", limit.seen.toSecsSinceEpoch()}};
}

AgentLimit limitFrom(const QJsonObject& json) {
    return {json.value("agent").toString(), json.value("minutes").toInt(), json.value("used").toDouble(),
            QDateTime::fromSecsSinceEpoch(json.value("resets").toInteger()), QDateTime::fromSecsSinceEpoch(json.value("seen").toInteger())};
}

/// 同一個額度只留最新的回報；重置之後舊數字沒有意義，由顯示的一方略過
/// Keeps the newest report of each limit. After its reset the old number means nothing, and whoever shows it skips it.
void keepNewest(QList<AgentLimit>& limits, const AgentLimit& limit) {
    const auto same = std::find_if(limits.begin(), limits.end(), [&limit](const AgentLimit& each) { return each.agent == limit.agent && each.windowMinutes == limit.windowMinutes; });
    if (same == limits.end()) {
        limits.append(limit);
    } else if (same->seen <= limit.seen) {
        *same = limit;
    }
}

/// Claude Code 的紀錄是 專案/對話.jsonl，子代理的在 專案/對話/ 底下
/// Claude Code's logs are project/conversation.jsonl, with those of sub-agents below project/conversation/.
QString claudeConversation(const QString& key) {
    const QString name = key.section(u'/', 1, 1);
    return name.endsWith(u".jsonl") ? name.chopped(6) : name;
}

/// 這些對話從什麼時候開始寫紀錄；Codex 的子代理各有自己的檔案，都在這之後 / When these conversations began. Codex's sub-agents have files of
/// their own, all written after that.
qint64 codexStart(const QList<UsageSource>& sources, const QSet<QString>& conversations, qint64 from) {
    // rollout-2026-12-20T17-40-22-<代號>.jsonl / rollout-2026-12-20T17-40-22-<id>.jsonl
    static const QRegularExpression pattern(QStringLiteral(R"(^rollout-(\d{4}-\d\d-\d\dT\d\d-\d\d-\d\d)-(.+)\.jsonl$)"));
    for (const UsageSource& source : sources) {
        if (source.agent != QLatin1StringView(kCodex)) {
            continue;
        }
        if (const QRegularExpressionMatch match = pattern.match(source.key); match.hasMatch() && conversations.contains(match.captured(2))) {
            from = std::min(from, QDateTime::fromString(match.captured(1), QStringLiteral("yyyy-MM-ddTHH-mm-ss")).toMSecsSinceEpoch());
        }
    }
    return from;
}

void addSources(QList<UsageSource>& sources, const char* agent, const QString& folder, bool keyIsFileName) {
    // 空的路徑會變成目前的資料夾 / An empty path would mean the current folder.
    if (folder.isEmpty()) {
        return;
    }
    const QDir root(folder);
    QDirIterator files(folder, {QStringLiteral("*.jsonl")}, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QFileInfo file = files.nextFileInfo();
        sources.append({QLatin1StringView(agent), keyIsFileName ? file.fileName() : root.relativeFilePath(file.filePath()), file.filePath(), file.size(),
                        file.lastModified(QTimeZone::UTC).toMSecsSinceEpoch()});
    }
}

QString logKey(const UsageSource& source) {
    return source.agent + u'|' + source.key;
}

}  // namespace

UsageTotal& UsageTotal::operator+=(const UsageTotal& other) {
    input += other.input;
    cacheWrite += other.cacheWrite;
    cacheRead += other.cacheRead;
    output += other.output;
    cost += other.cost;
    unpriced += other.unpriced;
    return *this;
}

UsageTotal& UsageTotal::operator-=(const UsageTotal& other) {
    return *this += UsageTotal{-other.input, -other.cacheWrite, -other.cacheRead, -other.output, -other.cost, -other.unpriced};
}

UsageFolders UsageFolders::of(const QProcessEnvironment& environment, const QString& home) {
    const QString claude = environment.value(QStringLiteral("CLAUDE_CONFIG_DIR"), QDir(home).filePath(QStringLiteral(".claude")));
    const QString codex = environment.value(QStringLiteral("CODEX_HOME"), QDir(home).filePath(QStringLiteral(".codex")));
    return {QDir(claude).filePath(QStringLiteral("projects")), {QDir(codex).filePath(QStringLiteral("sessions")), QDir(codex).filePath(QStringLiteral("archived_sessions"))}};
}

QList<UsageSource> findUsageSources(const UsageFolders& folders) {
    QList<UsageSource> sources;
    addSources(sources, kClaudeCode, folders.claude, false);
    // 封存時整個檔案搬到另一個資料夾，檔名不變 / Archiving moves the file to another folder under the same name.
    for (const QString& folder : folders.codex) {
        addSources(sources, kCodex, folder, true);
    }
    return sources;
}

void UsageLog::read(const UsageSource& source, const std::atomic_bool& cancelled, const std::function<void(qint64)>& progress) {
    if (source.size < offset_) {
        *this = UsageLog(agent_);
    }
    if (agent_ == QLatin1StringView(kClaudeCode)) {
        conversation_ = claudeConversation(source.key);
    }
    // 代理可能正在寫，也可能剛好刪掉它 / The agent may be writing to it, or may have just deleted it.
    QFile file(source.path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Unbuffered) || !file.seek(offset_)) {
        return;
    }
    progress(offset_);
    offset_ = forEachLine(file, offset_, cancelled, progress, [this](QByteArrayView line) { addLine(line); });
    if (!cancelled) {
        size_ = source.size;
        modified_ = source.modified;
    }
}

void UsageLog::addLine(QByteArrayView line) {
    agent_ == QLatin1StringView(kCodex) ? addCodex(line) : addClaude(line);
}

void UsageLog::addClaude(QByteArrayView line) {
    // 紀錄有好幾 GB，其中只有百分之幾是回覆。引號在文字裡會被跳脫，所以這串字只會是欄位。string_view 的搜尋比 Qt 的快一倍
    // The logs run to gigabytes of which a few percent are replies. Quotes inside text are escaped, so this can only be the field.
    // The search of string_view is twice as fast as Qt's.
    if (std::string_view(line.data(), static_cast<std::size_t>(line.size())).find(R"("type":"assistant")") == std::string_view::npos) {
        return;
    }
    const QJsonObject json = QJsonDocument::fromJson(QByteArray::fromRawData(line.data(), line.size())).object();
    const QJsonObject message = json.value("message").toObject();
    const QString model = message.value("model").toString();
    const QDateTime time = timeOf(json);
    // <synthetic> 是 Claude Code 自己寫的，沒有問過模型 / Claude Code writes <synthetic> itself, without asking a model.
    if (json.value("type").toString() != u"assistant" || !message.contains("usage") || model.isEmpty() || model.startsWith(u'<') || !time.isValid()) {
        return;
    }
    if (folder_.isEmpty()) {
        folder_ = QDir::cleanPath(json.value("cwd").toString());
    }
    const QString id = message.value("id").toString() + u'|' + json.value("requestId").toString();
    const auto before = std::find_if(recent_.cbegin(), recent_.cend(), [&id](const Counted& each) { return each.id == id; });
    if (before != recent_.cend()) {
        rows_[before->row] -= before->total;
        recent_.erase(before);
    }
    const Counted counted{id, {time.toLocalTime().date().toJulianDay(), model}, totalOf(model, claudeTokens(message.value("usage").toObject()))};
    rows_[counted.row] += counted.total;
    recent_.append(counted);
    if (recent_.size() > kRecentMessages) {
        recent_.removeFirst();
    }
}

void UsageLog::addCodex(QByteArrayView line) {
    const QByteArrayView head = line.first(std::min(line.size(), kHeadBytes));
    const bool counts = head.contains("\"token_count\"");
    if (!counts && !head.contains("\"turn_context\"") && !head.contains("\"session_meta\"")) {
        return;
    }
    const QJsonObject json = QJsonDocument::fromJson(QByteArray::fromRawData(line.data(), line.size())).object();
    const QJsonObject payload = json.value("payload").toObject();
    if (counts) {
        addCodexCount(payload, timeOf(json));
        return;
    }
    // 子代理的紀錄接著抄了上層的開頭，只有第一個是它自己的 / A sub-agent's log goes on with its parent's beginning, so only the first is its own.
    if (conversation_.isEmpty()) {
        conversation_ = payload.value("session_id").toString(payload.value("id").toString());
    }
    if (folder_.isEmpty() && payload.contains("cwd")) {
        folder_ = QDir::cleanPath(payload.value("cwd").toString());
    }
    model_ = payload.value("model").toString(model_);
}

void UsageLog::addCodexCount(const QJsonObject& payload, const QDateTime& time) {
    if (!time.isValid()) {
        return;
    }
    const QJsonObject rates = payload.value("rate_limits").toObject();
    // 有名字的是個別模型的額度，不是整個方案的 / A named one is the limit of a single model, not of the plan.
    if (rates.value("limit_name").toString().isEmpty()) {
        for (const char* window : {"primary", "secondary"}) {
            const QJsonObject limit = rates.value(QLatin1StringView(window)).toObject();
            if (limit.contains("used_percent")) {
                keepNewest(limits_, {agent_, limit.value("window_minutes").toInt(), limit.value("used_percent").toDouble(),
                                     QDateTime::fromSecsSinceEpoch(limit.value("resets_at").toInteger()), time});
            }
        }
    }
    const QJsonObject info = payload.value("info").toObject();
    const qint64 total = count(info.value("total_token_usage").toObject(), "total_tokens");
    if (total == lastTotal_) {
        return;
    }
    lastTotal_ = total;
    const QJsonObject usage = info.value("last_token_usage").toObject();
    RequestTokens tokens;
    tokens.cacheRead = count(usage, "cached_input_tokens");
    tokens.cacheWrite = count(usage, "cache_write_input_tokens");
    // Codex 的 input_tokens 已經包含快取，output_tokens 已經包含推理
    // Codex's input_tokens include the cached ones, and its output_tokens include the reasoning.
    tokens.input = std::max<qint64>(count(usage, "input_tokens") - tokens.cacheRead - tokens.cacheWrite, 0);
    tokens.output = count(usage, "output_tokens");
    rows_[{time.toLocalTime().date().toJulianDay(), model_}] += totalOf(model_, tokens);
}

QList<UsageRow> UsageLog::rows() const {
    QList<UsageRow> rows;
    for (auto it = rows_.cbegin(); it != rows_.cend(); ++it) {
        if (it.value().tokens() > 0) {
            rows.append({QDate::fromJulianDay(it.key().first), agent_, it.key().second, folder_, it.value(), conversation_});
        }
    }
    return rows;
}

QJsonObject UsageLog::save() const {
    QJsonArray rows;
    for (auto it = rows_.cbegin(); it != rows_.cend(); ++it) {
        rows.append(QJsonArray{it.key().first, it.key().second, toJson(it.value())});
    }
    QJsonArray recent;
    for (const Counted& each : recent_) {
        recent.append(QJsonArray{each.id, each.row.first, each.row.second, toJson(each.total)});
    }
    QJsonArray limits;
    for (const AgentLimit& limit : limits_) {
        limits.append(toJson(limit));
    }
    return {{"agent", agent_}, {"folder", folder_}, {"model", model_}, {"conversation", conversation_}, {"size", size_}, {"modified", modified_}, {"offset", offset_},
            {"total", lastTotal_}, {"recent", recent}, {"rows", rows}, {"limits", limits}};
}

UsageLog UsageLog::load(const QJsonObject& json) {
    UsageLog log(json.value("agent").toString());
    log.folder_ = json.value("folder").toString();
    log.model_ = json.value("model").toString();
    log.conversation_ = json.value("conversation").toString();
    log.size_ = json.value("size").toInteger(-1);
    log.modified_ = json.value("modified").toInteger();
    log.offset_ = json.value("offset").toInteger();
    log.lastTotal_ = json.value("total").toInteger();
    for (const QJsonValue& value : json.value("recent").toArray()) {
        const QJsonArray each = value.toArray();
        log.recent_.append({each.at(0).toString(), {each.at(1).toInteger(), each.at(2).toString()}, totalFrom(each.at(3).toArray())});
    }
    for (const QJsonValue& value : json.value("rows").toArray()) {
        const QJsonArray row = value.toArray();
        log.rows_.insert({row.at(0).toInteger(), row.at(1).toString()}, totalFrom(row.at(2).toArray()));
    }
    for (const QJsonValue& value : json.value("limits").toArray()) {
        log.limits_.append(limitFrom(value.toObject()));
    }
    return log;
}

UsageLedger UsageLedger::load(const QString& path) {
    UsageLedger ledger;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return ledger;
    }
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    // 花費在讀的時候就算好了，換了價目表要重讀 / The cost is worked out while reading, so new prices need the logs again.
    if (json.value("version").toInt() != kLedgerVersion || json.value("prices").toString() != pricesAsOf().toString(Qt::ISODate)) {
        return ledger;
    }
    const QJsonObject logs = json.value("logs").toObject();
    for (auto it = logs.begin(); it != logs.end(); ++it) {
        ledger.logs_.insert(it.key(), UsageLog::load(it.value().toObject()));
    }
    return ledger;
}

bool UsageLedger::save(const QString& path) const {
    QJsonObject logs;
    for (auto it = logs_.cbegin(); it != logs_.cend(); ++it) {
        logs.insert(it.key(), it.value().save());
    }
    const QByteArray content = QJsonDocument(QJsonObject{{"version", kLedgerVersion}, {"prices", pricesAsOf().toString(Qt::ISODate)}, {"logs", logs}}).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.commit();
}

bool UsageLedger::update(QList<UsageSource> sources, const QDateTime& since, const QSet<QString>& conversations, const std::atomic_bool& cancelled,
                         const std::function<void(const UsageReport&)>& report) {
    const qint64 from = since.isValid() ? since.toMSecsSinceEpoch() : 0;
    const qint64 codexFrom = codexStart(sources, conversations, from);
    sources.removeIf([&](const UsageSource& source) {
        const auto known = logs_.constFind(logKey(source));
        const bool isCodex = source.agent == QLatin1StringView(kCodex);
        const bool isOld = source.modified < (isCodex ? codexFrom : from) && (isCodex || !conversations.contains(claudeConversation(source.key)));
        return isOld || (known != logs_.cend() && known->isUpToDate(source));
    });
    std::sort(sources.begin(), sources.end(), [](const UsageSource& a, const UsageSource& b) { return a.modified > b.modified; });
    qint64 all = 0;
    for (const UsageSource& source : std::as_const(sources)) {
        all += source.size;
    }
    qint64 done = 0;
    QElapsedTimer sinceReport;
    sinceReport.start();
    for (const UsageSource& source : std::as_const(sources)) {
        const QString key = logKey(source);
        if (!logs_.contains(key)) {
            logs_.insert(key, UsageLog(source.agent));
        }
        logs_[key].read(source, cancelled, [&done](qint64 bytes) { done += bytes; });
        if (cancelled) {
            return true;
        }
        if (sinceReport.hasExpired(kReportMs)) {
            sinceReport.restart();
            UsageReport partial = this->report();
            partial.percent = static_cast<int>(std::min<qint64>(done * kPercent / std::max<qint64>(all, 1), kPercent - 1));
            report(partial);
        }
    }
    return !sources.isEmpty();
}

UsageReport UsageLedger::report() const {
    UsageReport report;
    for (const UsageLog& log : logs_) {
        report.rows.append(log.rows());
        for (const AgentLimit& limit : log.limits()) {
            keepNewest(report.limits, limit);
        }
    }
    return report;
}

QList<UsageLine> summarizeUsage(const QList<UsageRow>& rows, const UsageFilter& filter, UsageGroup group) {
    QMap<std::pair<QString, QString>, UsageTotal> totals;
    for (const UsageRow& row : rows) {
        if ((filter.from.isValid() && row.day < filter.from) || (!filter.folder.isEmpty() && !isWithin(row.folder, filter.folder))) {
            continue;
        }
        const QString name = group == UsageGroup::Model ? row.model : group == UsageGroup::Project ? row.folder : row.day.toString(Qt::ISODate);
        totals[{group == UsageGroup::Model ? row.agent : QString(), name}] += row.total;
    }
    QList<UsageLine> lines;
    for (auto it = totals.cbegin(); it != totals.cend(); ++it) {
        lines.append({it.key().first, it.key().second, it.value()});
    }
    std::stable_sort(lines.begin(), lines.end(), [group](const UsageLine& a, const UsageLine& b) {
        return group == UsageGroup::Day ? a.name > b.name : a.total.tokens() > b.total.tokens();
    });
    return lines;
}

QHash<QString, UsageTotal> conversationTotals(const QList<UsageRow>& rows) {
    QHash<QString, UsageTotal> totals;
    for (const UsageRow& row : rows) {
        totals[row.conversation] += row.total;
    }
    return totals;
}

QString shortCount(qint64 count) {
    constexpr double kStep = 1000;
    constexpr std::array kUnits = {" K", " M", " B"};
    if (count < static_cast<qint64>(kStep)) {
        return QLocale().toString(count);
    }
    double value = static_cast<double>(count) / kStep;
    std::size_t unit = 0;
    // 999.95 會進位成 1000.0，要換到下一個單位 / 999.95 would round to 1000.0, which belongs to the next unit.
    constexpr double kRoundsUp = 999.95;
    while (value >= kRoundsUp && unit + 1 < kUnits.size()) {
        value /= kStep;
        ++unit;
    }
    return QLocale().toString(value, 'f', 1) + QLatin1StringView(kUnits[unit]);
}

bool recordClaudeLimits(const QString& file, const QByteArray& statusLine) {
    const QJsonObject rates = QJsonDocument::fromJson(statusLine).object().value("rate_limits").toObject();
    QList<AgentLimit> limits = readClaudeLimits(file);
    bool changed = false;
    for (const auto& [name, minutes] : {std::pair("five_hour", kFiveHours), std::pair("seven_day", kSevenDays)}) {
        const QJsonObject window = rates.value(QLatin1StringView(name)).toObject();
        if (!window.contains("used_percentage")) {
            continue;
        }
        const AgentLimit limit{QLatin1StringView(kClaudeCode), minutes, window.value("used_percentage").toDouble(),
                               QDateTime::fromSecsSinceEpoch(window.value("resets_at").toInteger()), QDateTime::currentDateTimeUtc()};
        changed = changed || std::none_of(limits.cbegin(), limits.cend(), [&limit](const AgentLimit& each) {
            return each.windowMinutes == limit.windowMinutes && qFuzzyCompare(1 + each.usedPercent, 1 + limit.usedPercent) && each.resetsAt == limit.resetsAt;
        });
        keepNewest(limits, limit);
    }
    if (!changed) {
        return true;
    }
    QJsonArray json;
    for (const AgentLimit& limit : std::as_const(limits)) {
        json.append(toJson(limit));
    }
    const QByteArray content = QJsonDocument(json).toJson(QJsonDocument::Compact);
    QSaveFile output(file);
    return QDir().mkpath(QFileInfo(file).absolutePath()) && output.open(QIODevice::WriteOnly) && output.write(content) == content.size() && output.commit();
}

QList<AgentLimit> readClaudeLimits(const QString& path) {
    QList<AgentLimit> limits;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        for (const QJsonValue& value : QJsonDocument::fromJson(file.readAll()).array()) {
            limits.append(limitFrom(value.toObject()));
        }
    }
    return limits;
}

QJsonObject claudeStatusLine(const QString& helper, const QJsonObject& current) {
    // 路徑用正斜線：Claude Code 在 Windows 透過 Git Bash 執行，反斜線會被吃掉
    // Forward slashes, since Claude Code runs this through Git Bash on Windows, which would swallow backslashes.
    const QString path = QDir::fromNativeSeparators(helper);
    const QString program = path.contains(u' ') ? u'"' + path + u'"' : path;
    const QString before = current.value("command").toString();
    if (before.contains(QStringLiteral("--claude-limits"))) {
        return current;
    }
    QJsonObject line = current;
    line.insert("type", "command");
    line.insert("command", before.isEmpty() ? program + QStringLiteral(" --claude-limits") : program + QStringLiteral(" --claude-limits --pass-on | ") + before);
    return line;
}

}  // namespace je
