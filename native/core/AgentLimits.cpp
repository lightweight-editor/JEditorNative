#include "core/AgentLimits.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kPercent = 100;
constexpr int kFiveHours = 5 * 60;
constexpr int kSevenDays = 7 * 24 * 60;
constexpr int kSecondsPerMinute = 60;
constexpr int kOldSeconds = 30 * kSecondsPerMinute;
// 同時跑好幾個 Codex 時，最新的回報可能不在最新的檔案裡；有的檔案沒有回報，不算在內，但也不會一直找下去
// With several Codex running, the newest report may not be in the newest file. Logs without a report do not count, but the search ends at some point.
constexpr int kCodexReports = 3;
constexpr qsizetype kCodexLogs = 12;
constexpr qint64 kTailBytes = 1024 * 1024;
constexpr qint64 kMaxStateBytes = 32 * 1024 * 1024;

QDateTime fromSeconds(qint64 seconds) {
    return seconds > 0 ? QDateTime::fromSecsSinceEpoch(seconds) : QDateTime();
}

QJsonObject toJson(const AgentLimit& limit) {
    return {{"agent", limit.agent}, {"pool", limit.pool}, {"minutes", limit.windowMinutes}, {"used", limit.usedPercent},
            {"resets", limit.resetsAt.isValid() ? limit.resetsAt.toSecsSinceEpoch() : 0}, {"seen", limit.seen.toSecsSinceEpoch()}};
}

AgentLimit limitFrom(const QJsonObject& json) {
    return {json.value("agent").toString(), json.value("pool").toString(), json.value("minutes").toInt(), json.value("used").toDouble(),
            fromSeconds(json.value("resets").toInteger()), fromSeconds(json.value("seen").toInteger())};
}

bool isSameLimit(const AgentLimit& a, const AgentLimit& b) {
    return a.agent == b.agent && a.pool == b.pool && a.windowMinutes == b.windowMinutes;
}

void keepNewest(QList<AgentLimit>& limits, const AgentLimit& limit) {
    const auto same = std::find_if(limits.begin(), limits.end(), [&limit](const AgentLimit& each) { return isSameLimit(each, limit); });
    if (same == limits.end()) {
        limits.append(limit);
    } else if (same->seen <= limit.seen) {
        *same = limit;
    }
}

/// 只讀尾端：最新的回報在最後面，而紀錄可能有好幾百 MB / Only the end is read. The newest report is there, and a log can be hundreds of MB.
QList<AgentLimit> codexTail(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || !file.seek(std::max<qint64>(file.size() - kTailBytes, 0))) {
        return {};
    }
    const QList<QByteArray> lines = file.readAll().split('\n');
    for (auto line = lines.crbegin(); line != lines.crend(); ++line) {
        if (!line->contains("\"rate_limits\"")) {
            continue;
        }
        const QJsonObject json = QJsonDocument::fromJson(*line).object();
        const QList<AgentLimit> limits = codexLimits(json.value("payload").toObject(), QDateTime::fromString(json.value("timestamp").toString(), Qt::ISODateWithMs));
        if (!limits.isEmpty()) {
            return limits;
        }
    }
    return {};
}

constexpr char kPassesLimits[] = "--claude-limits";

struct JsonSpan {
    qsizetype begin = 0;
    qsizetype end = 0;
};

qsizetype afterString(const QByteArray& json, qsizetype quote) {
    qsizetype at = quote + 1;
    while (at < json.size() && json.at(at) != '"') {
        at += json.at(at) == '\\' ? 2 : 1;
    }
    return at + 1;
}

bool isJsonSpace(char character) {
    return character == ' ' || character == '\t' || character == '\n' || character == '\r';
}

/// 物件裡這個名稱的值在哪裡；內容必須已經確定是正確的 JSON / Where the value of this name is in an object. The JSON must be known to be valid.
std::optional<JsonSpan> memberOf(const QByteArray& json, const JsonSpan& object, const QByteArray& name) {
    int depth = 0;
    bool found = false;
    qsizetype begin = -1;
    for (qsizetype at = object.begin; at < object.end;) {
        const char character = json.at(at);
        const bool ends = depth == 1 && (character == ',' || character == '}');
        if (begin >= 0 && ends) {
            while (isJsonSpace(json.at(at - 1))) {
                --at;
            }
            return JsonSpan{begin, at};
        }
        if (found && begin < 0 && character != ':' && !isJsonSpace(character)) {
            begin = at;
        }
        if (character == '"') {
            const qsizetype after = afterString(json, at);
            // 值也可能剛好是這個字，後面有冒號的才是名稱 / A value may read the same. Only a name has a colon after it.
            qsizetype next = after;
            while (next < object.end && isJsonSpace(json.at(next))) {
                ++next;
            }
            found = found || (depth == 1 && next < object.end && json.at(next) == ':' && json.sliced(at + 1, after - at - 2) == name);
            at = after;
            continue;
        }
        depth += character == '{' || character == '[' ? 1 : character == '}' || character == ']' ? -1 : 0;
        ++at;
    }
    return std::nullopt;
}

/// Claude Code 在 Windows 用 Git Bash 執行狀態列，沒有引號的反斜線會被吃掉。正斜線在 PowerShell 也通，只有 cmd 會當成選項
/// Claude Code runs the status line through Git Bash on Windows, which swallows backslashes outside quotes. Forward slashes work in PowerShell
/// as well, and only cmd takes them for options.
QString readableByBash(QString command) {
#ifdef Q_OS_WIN
    static const QRegularExpression cmd(QStringLiteral(R"(^\s*"?(?:[^\s"]*[\\/])?cmd(?:\.exe)?\b)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression path(QStringLiteral(R"((?<![\w"'])(?:[A-Za-z]:|~)\\[^\s"'|&;<>]*)"));
    static const QRegularExpression separators(QStringLiteral(R"(\\+)"));
    if (command.contains(cmd)) {
        return command;
    }
    qsizetype from = 0;
    for (QRegularExpressionMatch match = path.match(command); match.hasMatch(); match = path.match(command, from)) {
        const QString readable = match.captured().replace(separators, QStringLiteral("/"));
        command.replace(match.capturedStart(), match.capturedLength(), readable);
        from = match.capturedStart() + readable.size();
    }
#endif
    return command;
}

QByteArray jsonString(const QString& text) {
    const QByteArray array = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return array.sliced(1, array.size() - 2);
}

}  // namespace

const AgentLimit& AgentQuota::tightest() const {
    return *std::min_element(windows.cbegin(), windows.cend(), [](const AgentLimit& a, const AgentLimit& b) { return a.left() < b.left(); });
}

QList<AgentQuota> currentQuotas(const QList<AgentLimit>& limits, const QDateTime& now) {
    QList<AgentLimit> newest;
    for (const AgentLimit& limit : limits) {
        keepNewest(newest, limit);
    }
    QList<AgentQuota> quotas;
    for (AgentLimit& limit : newest) {
        // 重置之後舊的數字沒有意義；沒有重置時間的，過了一個週期也一樣
        // After a reset the old number means nothing, and neither does one without a time of reset once a whole window has passed.
        const QDateTime ends = limit.resetsAt.isValid() ? limit.resetsAt : limit.seen.addSecs(static_cast<qint64>(limit.windowMinutes) * kSecondsPerMinute);
        if (limit.windowMinutes <= 0 || ends <= now) {
            continue;
        }
        limit.stale = limit.seen.secsTo(now) > kOldSeconds;
        const auto same = std::find_if(quotas.begin(), quotas.end(), [&limit](const AgentQuota& each) { return each.agent == limit.agent; });
        (same == quotas.end() ? quotas.emplaceBack(AgentQuota{limit.agent, {}}) : *same).windows.append(limit);
    }
    for (AgentQuota& quota : quotas) {
        std::stable_sort(quota.windows.begin(), quota.windows.end(), [](const AgentLimit& a, const AgentLimit& b) {
            return a.pool == b.pool ? a.windowMinutes < b.windowMinutes : a.pool < b.pool;
        });
    }
    std::stable_sort(quotas.begin(), quotas.end(), [](const AgentQuota& a, const AgentQuota& b) { return a.tightest().left() < b.tightest().left(); });
    return quotas;
}

QList<AgentLimit> codexLimits(const QJsonObject& payload, const QDateTime& time) {
    const QJsonObject rates = payload.value("rate_limits").toObject();
    // 有名字的是個別模型的額度，不是整個方案的 / A named one is the limit of a single model, not of the plan.
    if (!time.isValid() || !rates.value("limit_name").toString().isEmpty()) {
        return {};
    }
    QList<AgentLimit> limits;
    for (const char* window : {"primary", "secondary"}) {
        const QJsonObject limit = rates.value(QLatin1StringView(window)).toObject();
        if (limit.contains("used_percent")) {
            limits.append({QLatin1StringView(kCodex), {}, limit.value("window_minutes").toInt(), limit.value("used_percent").toDouble(), fromSeconds(limit.value("resets_at").toInteger()), time});
        }
    }
    return limits;
}

QList<AgentLimit> claudeOwnLimits(const QByteArray& state) {
    const QJsonObject cached = QJsonDocument::fromJson(state).object().value("cachedUsageUtilization").toObject();
    const QDateTime seen = QDateTime::fromMSecsSinceEpoch(cached.value("fetchedAtMs").toInteger());
    QList<AgentLimit> limits;
    for (const auto& [name, minutes] : {std::pair("five_hour", kFiveHours), std::pair("seven_day", kSevenDays)}) {
        const QJsonObject window = cached.value("utilization").toObject().value(QLatin1StringView(name)).toObject();
        const QDateTime resets = QDateTime::fromString(window.value("resets_at").toString(), Qt::ISODateWithMs);
        if (window.value("utilization").isDouble()) {
            limits.append({QLatin1StringView(kClaudeCode), {}, minutes, window.value("utilization_precise").toDouble(window.value("utilization").toDouble()), resets, seen});
        }
    }
    return limits;
}

QList<AgentLimit> antigravityLimits(const QByteArray& answer, const QDateTime& now) {
    QList<AgentLimit> limits;
    // 前後可能夾著紀錄訊息，回答是其中一整行 / Log messages may surround the answer, which is one whole line.
    for (const QByteArray& line : answer.split('\n')) {
        const QJsonObject command = QJsonDocument::fromJson(line.trimmed()).object().value("command").toObject();
        const QJsonArray groups = command.value("name").toString() == u"usage" ? command.value("data").toObject().value("groups").toArray() : QJsonArray();
        for (const QJsonValue& group : groups) {
            for (const QJsonValue& value : group.toObject().value("buckets").toArray()) {
                const QJsonObject bucket = value.toObject();
                const QString window = bucket.value("window").toString();
                const int minutes = window == u"weekly" ? kSevenDays : window == u"5h" ? kFiveHours : 0;
                // 停用的是不計量，不是還剩很多 / A disabled one is not metered, which is not the same as having plenty left.
                if (minutes == 0 || !bucket.value("remaining_fraction").isDouble() || bucket.value("disabled").toBool()) {
                    continue;
                }
                const QDateTime resets = QDateTime::fromString(bucket.value("reset_time").toString(), Qt::ISODateWithMs);
                limits.append({QLatin1StringView(kAntigravity), group.toObject().value("name").toString(), minutes, (1 - bucket.value("remaining_fraction").toDouble()) * kPercent,
                               resets.toSecsSinceEpoch() > 0 ? resets : QDateTime(), now});
            }
        }
    }
    return limits;
}

QList<AgentLimit> readLimits(const QString& path) {
    QList<AgentLimit> limits;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        for (const QJsonValue& value : QJsonDocument::fromJson(file.readAll()).array()) {
            limits.append(limitFrom(value.toObject()));
        }
    }
    return limits;
}

bool saveLimits(const QString& file, const QList<AgentLimit>& limits) {
    QJsonArray json;
    for (const AgentLimit& limit : limits) {
        json.append(toJson(limit));
    }
    const QByteArray content = QJsonDocument(json).toJson(QJsonDocument::Compact);
    QSaveFile output(file);
    return QDir().mkpath(QFileInfo(file).absolutePath()) && output.open(QIODevice::WriteOnly) && output.write(content) == content.size() && output.commit();
}

bool recordClaudeLimits(const QString& file, const QByteArray& statusLine) {
    const QJsonObject rates = QJsonDocument::fromJson(statusLine).object().value("rate_limits").toObject();
    QList<AgentLimit> limits = readLimits(file);
    bool changed = false;
    for (const auto& [name, minutes] : {std::pair("five_hour", kFiveHours), std::pair("seven_day", kSevenDays)}) {
        const QJsonObject window = rates.value(QLatin1StringView(name)).toObject();
        if (!window.value("used_percentage").isDouble()) {
            continue;
        }
        const AgentLimit limit{QLatin1StringView(kClaudeCode), {}, minutes, window.value("used_percentage").toDouble(), fromSeconds(window.value("resets_at").toInteger()), QDateTime::currentDateTimeUtc()};
        changed = changed || std::none_of(limits.cbegin(), limits.cend(), [&limit](const AgentLimit& each) {
            return isSameLimit(each, limit) && qFuzzyCompare(1 + each.usedPercent, 1 + limit.usedPercent)
                   && each.resetsAt == limit.resetsAt && each.seen.secsTo(limit.seen) < kOldSeconds;
        });
        keepNewest(limits, limit);
    }
    return !changed || saveLimits(file, limits);
}

static QString statusLineCommand(const QByteArray& settings) {
    return QJsonDocument::fromJson(settings).object().value("statusLine").toObject().value("command").toString();
}

static QRegularExpressionMatch helperIn(const QString& command) {
    static const QRegularExpression helper(QStringLiteral(R"j((?|"([^"]+)"|'([^']+)'|([^\s"'|&;<>]+))(?=\s+--claude-limits\b))j"));
    return helper.match(command);
}

QJsonObject claudeStatusLine(const QString& helper, const QJsonObject& current) {
    // 路徑用正斜線：Claude Code 在 Windows 透過 Git Bash 執行，反斜線會被吃掉
    // Forward slashes, since Claude Code runs this through Git Bash on Windows, which would swallow backslashes.
    const QString path = QDir::fromNativeSeparators(helper);
    const QString program = path.contains(u' ') ? u'"' + path + u'"' : path;
    QString before = current.value("command").toString();
    QJsonObject line = current;
    if (before.contains(QLatin1StringView(kPassesLimits))) {
        if (const QRegularExpressionMatch old = helperIn(before); old.hasMatch()) {
            line.insert("command", before.replace(old.capturedStart(), old.capturedLength(), program));
        }
        return line;
    }
    line.insert("type", "command");
    line.insert("command", before.isEmpty() ? program + QStringLiteral(" --claude-limits") : program + QStringLiteral(" --claude-limits --pass-on | ") + readableByBash(before));
    return line;
}

bool passesClaudeLimits(const QByteArray& settings) {
    return statusLineCommand(settings).contains(QLatin1StringView(kPassesLimits));
}

QString claudeLimitsHelper(const QByteArray& settings) {
    return helperIn(statusLineCommand(settings)).captured(1);
}

bool receivesClaudeLimits(const QByteArray& settings) {
    // 使用者自己改寫的路徑（~、環境變數）不去猜 / A path the user wrote another way (~, a variable) is not guessed at.
    const QFileInfo helper(claudeLimitsHelper(settings));
    return passesClaudeLimits(settings) && (!helper.isAbsolute() || helper.exists());
}

std::optional<QByteArray> connectClaudeLimits(const QByteArray& settings, const QString& helper) {
    const QByteArray json = settings.trimmed().isEmpty() ? QByteArrayLiteral("{\n}\n") : settings;
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isObject()) {
        return std::nullopt;
    }
    const QJsonObject current = document.object().value("statusLine").toObject();
    const QByteArray command = jsonString(claudeStatusLine(helper, current).value("command").toString());
    const JsonSpan whole{json.indexOf('{'), json.size()};
    const std::optional<JsonSpan> line = memberOf(json, whole, "statusLine");
    const std::optional<JsonSpan> old = line && !current.isEmpty() ? memberOf(json, *line, "command") : std::nullopt;
    QByteArray result = json;
    if (old) {
        return result.replace(old->begin, old->end - old->begin, command);
    }
    const QByteArray newline = json.contains("\r\n") ? "\r\n" : "\n";
    const QByteArray value = "{" + newline + "    \"type\": \"command\"," + newline + "    \"command\": " + command + newline + "  }";
    if (line) {
        return result.replace(line->begin, line->end - line->begin, value);
    }
    return result.insert(whole.begin + 1, newline + "  \"statusLine\": " + value + (document.object().isEmpty() ? QByteArray() : QByteArray(",")));
}

bool AgentLimitReader::isClaudeConnected() const {
    QFile settings(folders_.claudeSettings);
    return settings.size() <= kMaxStateBytes && settings.open(QIODevice::ReadOnly) && receivesClaudeLimits(settings.readAll());
}

bool AgentLimitReader::usesClaude() const {
    return QFileInfo::exists(folders_.claude) || QFileInfo::exists(folders_.claudeState);
}

bool AgentLimitReader::add(QList<AgentLimit>& limits, const QString& path, const std::function<QList<AgentLimit>(const QString&)>& parse, bool onlyGrows) {
    const QFileInfo file(path);
    if (!file.exists()) {
        return false;
    }
    Known& known = known_[path];
    const qint64 modified = file.lastModified().toMSecsSinceEpoch();
    if (known.size != file.size() || known.modified != modified) {
        // 正在改寫時可能讀不到東西，先留著舊的 / While it is being rewritten there may be nothing to read, so the old ones stay for now.
        const QList<AgentLimit> read = parse(path);
        if (read.isEmpty() && !onlyGrows) {
            known.size = -1;
        } else {
            known = {file.size(), modified, read};
        }
    }
    limits.append(known.limits);
    return !known.limits.isEmpty();
}

QList<AgentLimit> AgentLimitReader::read(bool force) {
    if (force) {
        // 手動重讀時保留上一份有效回報，以防剛好碰到寫入。 / Keep the last good report if a manual read catches a write.
        for (Known& known : known_) {
            known.size = -1;
        }
    }
    QList<AgentLimit> limits;
    const QDir config(configFolder_);
    add(limits, config.filePath(QLatin1StringView(kClaudeLimitsFile)), &readLimits);
    add(limits, config.filePath(QLatin1StringView(kAntigravityLimitsFile)), &readLimits);
    add(limits, folders_.claudeState, [](const QString& path) {
        QFile file(path);
        return file.size() <= kMaxStateBytes && file.open(QIODevice::ReadOnly) ? claudeOwnLimits(file.readAll()) : QList<AgentLimit>();
    });
    QList<UsageSource> logs = findUsageSources(folders_, QLatin1StringView(kCodex));
    const qsizetype newest = std::min(logs.size(), kCodexLogs);
    std::partial_sort(logs.begin(), logs.begin() + newest, logs.end(), [](const UsageSource& a, const UsageSource& b) { return a.modified > b.modified; });
    int reports = 0;
    for (qsizetype i = 0; i < newest && reports < kCodexReports; ++i) {
        reports += add(limits, logs.at(i).path, &codexTail, true) ? 1 : 0;
    }
    return limits;
}

}  // namespace je
