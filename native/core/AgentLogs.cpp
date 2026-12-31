#include "core/AgentLogs.h"

#include "core/AgentStores.h"
#include "core/LogState.h"
#include "core/SqliteReader.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace je {

namespace {

using Phase = AgentSession::Phase;

// 第一行帶著代理的整份指示 / The first line carries the agent's complete instructions.
constexpr qint64 kMaxFirstLine = 1024 * 1024;
constexpr qint64 kMaxListBytes = 4 * 1024 * 1024;
// 舊版整段對話寫成一個檔案 / Older versions wrote a whole conversation as one file.
constexpr qint64 kMaxWholeBytes = 256 * 1024 * 1024;
constexpr qint64 kTailBytes = 256 * 1024;
constexpr qsizetype kHeadBytes = 300;
constexpr qsizetype kShortId = 8;
constexpr double kMsPerSecond = 1000;
// Copilot 以十億分之一的 AI 額度計，一個額度 0.01 美元 / Copilot counts in billionths of an AI credit, and one credit is 0.01 dollars.
constexpr double kNanoCreditsPerDollar = 1e11;

struct AgentFormat {
    const char* agent;
    LogFormat format;
};
constexpr std::array kFormats{
    AgentFormat{kClaudeCode, LogFormat::Claude}, AgentFormat{kCodex, LogFormat::Codex}, AgentFormat{kGemini, LogFormat::Gemini},
    AgentFormat{kAntigravity, LogFormat::Antigravity}, AgentFormat{kCopilot, LogFormat::Copilot}, AgentFormat{kOpenCode, LogFormat::OpenCode},
    AgentFormat{kKilo, LogFormat::OpenCode}, AgentFormat{kQwen, LogFormat::Qwen}, AgentFormat{kKimi, LogFormat::Kimi},
    AgentFormat{kPi, LogFormat::Pi}, AgentFormat{kDroid, LogFormat::Droid}, AgentFormat{kGoose, LogFormat::Goose}, AgentFormat{kCrush, LogFormat::Crush},
};

QJsonObject parse(QByteArrayView line) {
    return QJsonDocument::fromJson(QByteArray::fromRawData(line.data(), line.size())).object();
}

// string_view 的搜尋比 Qt 的快一倍，而紀錄可能有好幾 GB / The search of string_view is twice as fast as Qt's, and logs can run to gigabytes.
bool holds(QByteArrayView line, std::string_view text) {
    return std::string_view(line.data(), static_cast<std::size_t>(line.size())).find(text) != std::string_view::npos;
}

qint64 count(const QJsonObject& usage, const char* name) {
    return std::max<qint64>(usage.value(QLatin1StringView(name)).toInteger(), 0);
}

QDateTime isoTime(const QJsonObject& line) {
    return QDateTime::fromString(line.value("timestamp").toString(), Qt::ISODateWithMs);
}

QDateTime fromMs(qint64 ms) {
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC);
}

QByteArray readAll(const QString& path, qint64 limit) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.size() <= limit ? file.readAll() : QByteArray();
}

QJsonObject readJson(const QString& path, qint64 limit = kMaxListBytes) {
    return QJsonDocument::fromJson(readAll(path, limit)).object();
}

/// 還沒併回去的部分寫在旁邊的檔案裡 / What has not been merged back into a database yet is in a file next to it.
void addPending(UsageSource& source) {
    if (const QFileInfo log(source.path + QStringLiteral("-wal")); log.exists()) {
        source.size += log.size();
        source.modified = std::max(source.modified, log.lastModified(QTimeZone::UTC).toMSecsSinceEpoch());
    }
}

QByteArray firstLine(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readLine(kMaxFirstLine) : QByteArray();
}

/// 提示裡已經包含快取的部分時，把它分出來 / Splits off what came from the cache where the prompt includes it.
void splitCache(RequestTokens& tokens) {
    if (tokens.cacheRead + tokens.cacheWrite <= tokens.input) {
        tokens.input -= tokens.cacheRead + tokens.cacheWrite;
    }
}

/// 從路徑看出是哪一段對話 / Which conversation it is, from the path.
QString conversationOf(LogFormat format, const QString& key) {
    const QString name = key.section(u'/', -1);
    switch (format) {
        case LogFormat::Claude: {
            // 專案/對話.jsonl，子代理的在 專案/對話/ 底下 / project/conversation.jsonl, with those of sub-agents below project/conversation/.
            const QString second = key.section(u'/', 1, 1);
            return second.endsWith(u".jsonl") ? second.chopped(6) : second;
        }
        case LogFormat::Gemini:
            // 專案/chats/session-時間-前八碼.jsonl，子代理的在 專案/chats/上層的代號/ 底下
            // project/chats/session-time-first eight.jsonl, with those of sub-agents below project/chats/id of the parent/.
            return key.count(u'/') > 2 ? key.section(u'/', 2, 2).left(kShortId) : name.section(u'.', 0, 0).section(u'-', -1);
        case LogFormat::Copilot:
            return key.section(u'/', 0, 0);
        case LogFormat::Kimi:
            return key.section(u'/', 1, 1);
        case LogFormat::Pi:
            return name.section(u'.', 0, 0).section(u'_', -1);
        case LogFormat::Qwen:
        case LogFormat::Droid:
        case LogFormat::Antigravity:
            return name.section(u'.', 0, 0);
        default:
            return {};
    }
}

void addFiles(QList<UsageSource>& sources, const LogPlace& place, const QString& folder, bool keyIsFileName) {
    const LogFormat format = logFormat(place.agent);
    const QDir root(place.folder);
    QDirIterator files(folder, {place.names}, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QFileInfo file = files.nextFileInfo();
        UsageSource source{place.agent, keyIsFileName ? file.fileName() : root.relativeFilePath(file.filePath()), file.filePath(), file.size(),
                           file.lastModified(QTimeZone::UTC).toMSecsSinceEpoch(), {}, {}};
        source.conversation = conversationOf(format, source.key);
        if (isDatabase(format)) {
            addPending(source);
        } else if (format == LogFormat::Codex) {
            const LogState current = currentLogState(file);
            source.size = current.size;
            source.modified = current.modified;
        }
        sources.append(source);
    }
}

void addPlace(QList<UsageSource>& sources, const LogPlace& place) {
    // 空的路徑會變成目前的資料夾 / An empty path would mean the current folder.
    if (place.folder.isEmpty() || !QFileInfo::exists(place.folder) || (isDatabase(logFormat(place.agent)) && !SqliteReader::isAvailable())) {
        return;
    }
    if (place.inside.isEmpty()) {
        addFiles(sources, place, place.folder, false);
        return;
    }
    const QDir root(place.folder);
    const QStringList folders = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& each : folders) {
        const qsizetype first = sources.size();
        addFiles(sources, place, root.filePath(each + u'/' + place.inside), false);
        if (place.agent == QLatin1StringView(kGemini) && sources.size() > first) {
            const QString project = QString::fromUtf8(readAll(root.filePath(each + QStringLiteral("/.project_root")), kMaxListBytes)).trimmed();
            std::for_each(sources.begin() + first, sources.end(), [&project](UsageSource& source) { source.folder = QDir::cleanPath(project); });
        }
    }
}

/// 改寫成新格式後，舊的檔案還在 / After it was rewritten in the new format, the old file is still there.
void dropRewritten(QList<UsageSource>& sources) {
    QSet<QString> rewritten;
    for (const UsageSource& source : std::as_const(sources)) {
        if (source.agent == QLatin1StringView(kGemini) && source.path.endsWith(u".jsonl")) {
            rewritten.insert(source.path.chopped(1));
        }
    }
    sources.removeIf([&rewritten](const UsageSource& source) { return rewritten.contains(source.path); });
}

void addCrush(QList<UsageSource>& sources, const QStringList& lists) {
    QSet<QString> known;
    for (const QString& list : lists) {
        const QJsonArray projects = readJson(list).value("projects").toArray();
        for (const QJsonValue& project : projects) {
            const QString folder = QDir::cleanPath(project.toObject().value("path").toString());
            const QString path = QDir(QDir(folder).filePath(project.toObject().value("data_dir").toString())).filePath(QStringLiteral("crush.db"));
            const QFileInfo file(path);
            if (folder.isEmpty() || known.contains(path) || !file.isFile() || !SqliteReader::isAvailable()) {
                continue;
            }
            known.insert(path);
            sources.append({QLatin1StringView(kCrush), path, path, file.size(), file.lastModified(QTimeZone::UTC).toMSecsSinceEpoch(), {}, folder});
            addPending(sources.last());
        }
    }
}

/// Kimi 的紀錄沒有寫專案資料夾，要查它自己的清單 / Kimi's logs do not say the project's folder, so its own lists are asked.
void addKimiFolders(QList<UsageSource>& sources) {
    QHash<QString, QHash<QString, QString>> known;
    for (UsageSource& source : sources) {
        if (source.agent != QLatin1StringView(kKimi)) {
            continue;
        }
        const QString root = source.path.chopped(source.key.size() + 1).section(u'/', 0, -2);
        if (!known.contains(root)) {
            QHash<QString, QString>& folders = known[root];
            const QJsonObject workspaces = readJson(root + QStringLiteral("/workspaces.json")).value("workspaces").toObject();
            for (auto it = workspaces.begin(); it != workspaces.end(); ++it) {
                folders.insert(it.key(), it.value().toObject().value("root").toString());
            }
            const QJsonArray older = readJson(root + QStringLiteral("/kimi.json")).value("work_dirs").toArray();
            for (const QJsonValue& each : older) {
                const QString path = each.toObject().value("path").toString();
                folders.insert(QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Md5).toHex()), path);
            }
        }
        source.folder = known.value(root).value(source.key.section(u'/', 0, 0));
    }
}

LoggedUse geminiUse(const QJsonObject& message) {
    const QJsonObject usage = message.value("tokens").toObject();
    RequestTokens tokens;
    tokens.input = count(usage, "input");
    tokens.cacheRead = count(usage, "cached");
    splitCache(tokens);
    tokens.input += count(usage, "tool");
    tokens.output = count(usage, "output") + count(usage, "thoughts");
    return {.id = message.value("id").toString(), .time = isoTime(message), .model = message.value("model").toString(), .tokens = tokens};
}

LoggedUse qwenUse(const QJsonObject& line) {
    const QJsonObject usage = line.value("usageMetadata").toObject();
    const qint64 prompt = count(usage, "promptTokenCount");
    const qint64 answer = count(usage, "candidatesTokenCount");
    const qint64 thoughts = count(usage, "thoughtsTokenCount");
    const QJsonValue total = usage.value("totalTokenCount");
    RequestTokens tokens;
    tokens.input = prompt;
    tokens.cacheRead = count(usage, "cachedContentTokenCount");
    splitCache(tokens);
    // 有的服務已經把推理算進回答，看總數才知道 / Some services count the reasoning in the answer already, which only the total tells.
    const bool includesThoughts = total.isDouble() && (total.toInteger() == prompt + answer || (total.toInteger() == 0 && answer > 0));
    tokens.output = includesThoughts ? answer : answer + thoughts;
    return {.id = line.value("uuid").toString(), .time = isoTime(line), .model = line.value("model").toString(), .tokens = tokens};
}

LoggedUse copilotUse(const QJsonObject& line, const LogContext& context) {
    const QJsonObject usage = line.value("data").toObject().value("usage").toObject();
    RequestTokens tokens;
    tokens.input = count(usage, "inputTokens");
    tokens.output = count(usage, "outputTokens");
    tokens.cacheRead = count(usage, "cacheReadTokens");
    tokens.cacheWrite = count(usage, "cacheWriteTokens");
    splitCache(tokens);
    LoggedUse use{.id = line.value("id").toString(), .time = isoTime(line), .model = usage.value("model").toString(context.model), .tokens = tokens};
    if (const double credits = usage.value("copilotUsage").toObject().value("totalNanoAiu").toDouble(); credits > 0) {
        use.cost = credits / kNanoCreditsPerDollar;
    }
    return use;
}

LoggedUse piUse(const QJsonObject& line) {
    const QJsonObject message = line.value("message").toObject();
    const QJsonObject usage = message.value("usage").toObject();
    RequestTokens tokens;
    tokens.input = count(usage, "input");
    tokens.output = count(usage, "output");
    tokens.cacheRead = count(usage, "cacheRead");
    tokens.longCacheWrite = count(usage, "cacheWrite1h");
    tokens.cacheWrite = std::max<qint64>(count(usage, "cacheWrite") - tokens.longCacheWrite, 0);
    LoggedUse use{.id = line.value("id").toString(), .time = isoTime(line), .model = message.value("model").toString(), .tokens = tokens};
    if (const double cost = usage.value("cost").toObject().value("total").toDouble(); cost > 0) {
        use.cost = cost;
    }
    return use;
}

RequestTokens kimiTokens(const QJsonObject& usage, bool isOlder) {
    RequestTokens tokens;
    tokens.input = count(usage, isOlder ? "input_other" : "inputOther");
    tokens.output = count(usage, "output");
    tokens.cacheRead = count(usage, isOlder ? "input_cache_read" : "inputCacheRead");
    tokens.cacheWrite = count(usage, isOlder ? "input_cache_creation" : "inputCacheCreation");
    return tokens;
}

std::optional<LoggedUse> kimiUse(QByteArrayView line, LogContext& context) {
    if (holds(line, "\"StatusUpdate\"")) {
        const QJsonObject json = parse(line);
        const QJsonObject payload = json.value("message").toObject().value("payload").toObject();
        return LoggedUse{.id = payload.value("message_id").toString(), .time = fromMs(static_cast<qint64>(json.value("timestamp").toDouble() * kMsPerSecond)),
                         .model = {}, .tokens = kimiTokens(payload.value("token_usage").toObject(), true)};
    }
    if (holds(line, "\"llm.request\"")) {
        context.model = parse(line).value("model").toString(context.model);
        return std::nullopt;
    }
    if (!holds(line, "\"usage.record\"")) {
        return std::nullopt;
    }
    const QJsonObject json = parse(line);
    // 其他的是加總，會重複 / The others are sums and would count twice.
    if (json.value("type").toString() != u"usage.record" || json.value("usageScope").toString() != u"turn") {
        return std::nullopt;
    }
    return LoggedUse{.id = {}, .time = fromMs(json.value("time").toInteger()), .model = json.value("model").toString(context.model),
                     .tokens = kimiTokens(json.value("usage").toObject(), false)};
}

std::optional<LoggedUse> copilotLine(QByteArrayView line, LogContext& context) {
    if (holds(line, "\"session.usage_record\"")) {
        const QJsonObject json = parse(line);
        return json.value("type").toString() == u"session.usage_record" ? std::optional(copilotUse(json, context)) : std::nullopt;
    }
    if (context.folder.isEmpty() && holds(line, "\"session.start\"")) {
        const QJsonObject data = parse(line).value("data").toObject();
        context.folder = QDir::cleanPath(data.value("context").toObject().value("cwd").toString());
    } else if (holds(line, "\"session.model_change\"")) {
        context.model = parse(line).value("data").toObject().value("newModel").toString(context.model);
    }
    return std::nullopt;
}

std::optional<LoggedUse> piLine(QByteArrayView line, LogContext& context) {
    if (!context.begins.isValid() && holds(line, "\"type\":\"session\"")) {
        const QJsonObject json = parse(line);
        context.folder = QDir::cleanPath(json.value("cwd").toString());
        context.begins = isoTime(json);
        return std::nullopt;
    }
    if (!holds(line, "\"usage\"") || !holds(line, "\"assistant\"")) {
        return std::nullopt;
    }
    const QJsonObject json = parse(line);
    // 從別的對話分出來的，開頭抄了那段對話 / One that branched off begins with a copy of the other conversation.
    const bool isCopy = context.begins.isValid() && isoTime(json) < context.begins;
    return json.value("type").toString() == u"message" && !isCopy ? std::optional(piUse(json)) : std::nullopt;
}

std::optional<LoggedUse> qwenLine(QByteArrayView line, LogContext& context) {
    if (!holds(line, "\"usageMetadata\"")) {
        return std::nullopt;
    }
    const QJsonObject json = parse(line);
    if (context.folder.isEmpty()) {
        context.folder = QDir::cleanPath(json.value("cwd").toString());
    }
    return json.value("type").toString() == u"assistant" ? std::optional(qwenUse(json)) : std::nullopt;
}

/// 檔案裡是整段對話的總數，沒有每次請求的 / The file holds the total of the whole conversation rather than each request.
LoggedUse droidUse(const QJsonObject& json, const UsageSource& source) {
    const QJsonObject usage = json.value("tokenUsage").toObject();
    LoggedUse use{.id = {}, .time = fromMs(source.modified), .model = json.value("model").toString(), .tokens = {}};
    use.tokens.input = count(usage, "inputTokens");
    use.tokens.output = count(usage, "outputTokens") + count(usage, "thinkingTokens");
    use.tokens.cacheRead = count(usage, "cacheReadTokens");
    use.tokens.cacheWrite = count(usage, "cacheCreationTokens");
    use.conversation = source.conversation;
    use.isRunningTotal = true;
    return use;
}

std::optional<Phase> geminiPhase(const QJsonObject& line) {
    const QString type = line.value("type").toString();
    if (type == u"user") {
        return Phase::Working;
    }
    // 還有工具要執行，或結果要交回去 / Tools are still to run, or their results to be handed back.
    return type == u"gemini" ? std::optional(line.value("toolCalls").toArray().isEmpty() ? Phase::Done : Phase::Working)
                             : type == u"error" ? std::optional(Phase::Done) : std::nullopt;
}

std::optional<Phase> copilotPhase(const QString& type) {
    static const QSet<QString> working{"user.message", "assistant.turn_start", "assistant.message", "tool.execution_start", "tool.execution_complete"};
    static const QSet<QString> done{"assistant.turn_end", "session.shutdown", "session.error", "abort"};
    return working.contains(type) ? std::optional(Phase::Working) : done.contains(type) ? std::optional(Phase::Done) : std::nullopt;
}

std::optional<Phase> qwenPhase(const QJsonObject& line) {
    const QString type = line.value("type").toString();
    if (type != u"assistant") {
        return type == u"user" || type == u"tool_result" ? std::optional(Phase::Working) : std::nullopt;
    }
    const QJsonArray parts = line.value("message").toObject().value("parts").toArray();
    const bool calls = std::any_of(parts.cbegin(), parts.cend(), [](const QJsonValue& part) { return part.toObject().contains("functionCall"); });
    return calls ? Phase::Working : Phase::Done;
}

std::optional<Phase> piPhase(const QJsonObject& line) {
    if (line.value("type").toString() != u"message") {
        return std::nullopt;
    }
    const QJsonObject message = line.value("message").toObject();
    const QString role = message.value("role").toString();
    const bool isOver = role == u"assistant" && message.value("stopReason").toString() != u"toolUse";
    return role == u"assistant" || role == u"user" || role == u"toolResult" ? std::optional(isOver ? Phase::Done : Phase::Working) : std::nullopt;
}

std::optional<Phase> codexPhase(QByteArrayView line) {
    // Codex 每一行的種類都寫在最前面 / Codex names the kind of each line at its start.
    const QByteArrayView head = line.first(std::min(line.size(), kHeadBytes));
    const bool started = head.contains("\"task_started\"");
    const bool ended = head.contains("\"task_complete\"") || head.contains("\"turn_aborted\"");
    return head.contains("\"event_msg\"") && (started || ended) ? std::optional(started ? Phase::Working : Phase::Done) : std::nullopt;
}

std::optional<Phase> phaseOfLine(LogFormat format, QByteArrayView line) {
    switch (format) {
        case LogFormat::Codex:
            return codexPhase(line);
        case LogFormat::Gemini:
            return geminiPhase(parse(line));
        case LogFormat::Copilot:
            return copilotPhase(parse(line).value("type").toString());
        case LogFormat::Qwen:
            return qwenPhase(parse(line));
        case LogFormat::Pi:
            return piPhase(parse(line));
        default:
            return std::nullopt;
    }
}

QList<LogPlace> placesOf(const QProcessEnvironment& environment, const QString& home) {
    const auto at = [&](const char* variable, const char* otherwise) {
        const QString set = environment.value(QLatin1StringView(variable));
        return set.isEmpty() ? QDir(home).filePath(QLatin1StringView(otherwise)) : QDir::fromNativeSeparators(set);
    };
    const QString google = QDir::cleanPath(at("GEMINI_CLI_HOME", ".")) + QStringLiteral("/.gemini");
    const QString data = at("XDG_DATA_HOME", ".local/share");
    const QString roaming = at("APPDATA", "AppData/Roaming");
    const QString mac = QDir(home).filePath(QStringLiteral("Library/Application Support"));
    QList<LogPlace> places{
        {kGemini, google + "/tmp", "*.jsonl", "chats"},
        {kGemini, google + "/tmp", "session-*.json", "chats"},
        {kAntigravity, google + "/antigravity-cli/conversations", "*.db", {}},
        {kCopilot, at("COPILOT_HOME", ".copilot") + "/session-state", "events.jsonl", {}},
        {kQwen, QDir(home).filePath(".qwen/projects"), "*.jsonl", "chats"},
        {kKimi, QDir(home).filePath(".kimi-code/sessions"), "wire.jsonl", {}},
        {kKimi, QDir(home).filePath(".kimi/sessions"), "wire.jsonl", {}},
        {kPi, at("PI_CODING_AGENT_DIR", ".pi/agent") + "/sessions", "*.jsonl", {}},
        {kDroid, QDir(home).filePath(".factory/sessions"), "*.settings.json", {}},
        {kOpenCode, data + "/opencode", "opencode*.db", {}},
        {kKilo, data + "/kilo", "kilo*.db", {}},
    };
    // 每個系統與舊版各有自己的地方；設了 GOOSE_PATH_ROOT 就只有那裡 / Each system and older versions have their own place, unless GOOSE_PATH_ROOT is set.
    const QString own = environment.value(QStringLiteral("GOOSE_PATH_ROOT"));
    const QStringList roots = own.isEmpty() ? QStringList{roaming + "/Block/goose/data", mac + "/Block/goose", mac + "/goose", data + "/goose", data + "/Block/goose"}
                                            : QStringList{QDir::fromNativeSeparators(own) + "/data"};
    for (const QString& root : roots) {
        places.append({kGoose, root + "/sessions", "sessions.db", {}});
    }
    return places;
}

}  // namespace

LogFormat logFormat(const QString& agent) {
    const auto found = std::find_if(kFormats.cbegin(), kFormats.cend(), [&agent](const AgentFormat& each) { return agent == QLatin1StringView(each.agent); });
    return found == kFormats.cend() ? LogFormat::None : found->format;
}

bool UsageSource::isReadWhole() const {
    return isDatabase(logFormat(agent)) || path.endsWith(u".json");
}

UsageFolders UsageFolders::of(const QProcessEnvironment& environment, const QString& home) {
    const QString claude = environment.value(QStringLiteral("CLAUDE_CONFIG_DIR"), QDir(home).filePath(QStringLiteral(".claude")));
    const QString codex = environment.value(QStringLiteral("CODEX_HOME"), QDir(home).filePath(QStringLiteral(".codex")));
    const auto list = [&](const char* variable, const char* otherwise, const char* below) {
        const QString set = environment.value(QLatin1StringView(variable));
        return QDir::fromNativeSeparators(set.isEmpty() ? QDir(home).filePath(QLatin1StringView(otherwise)) : set) + QLatin1StringView(below);
    };
    return {QDir(claude).filePath(QStringLiteral("projects")),
            {QDir(codex).filePath(QStringLiteral("sessions")), QDir(codex).filePath(QStringLiteral("archived_sessions"))},
            placesOf(environment, home),
            {list("CRUSH_GLOBAL_DATA", ".local/share/crush", "/projects.json"), list("XDG_DATA_HOME", ".local/share", "/crush/projects.json"),
             list("LOCALAPPDATA", "AppData/Local", "/crush/projects.json")},
            // 換了設定資料夾，它就放在那裡面，否則在家目錄 / In the settings folder when that was moved, otherwise in the home folder.
            QDir(environment.contains(QStringLiteral("CLAUDE_CONFIG_DIR")) ? claude : home).filePath(QStringLiteral(".claude.json")),
            QDir(claude).filePath(QStringLiteral("settings.json"))};
}

UsageFolders UsageFolders::ofThisComputer() {
    const QProcessEnvironment all = QProcessEnvironment::systemEnvironment();
    const QString home = all.value(QStringLiteral("JEDITOR_AGENT_HOME"));
    if (home.isEmpty()) {
        return of(all, QDir::homePath());
    }
    QProcessEnvironment own;
    for (const QString& name : {QStringLiteral("CLAUDE_CONFIG_DIR"), QStringLiteral("CODEX_HOME")}) {
        if (all.contains(name)) {
            own.insert(name, all.value(name));
        }
    }
    return of(own, QDir::fromNativeSeparators(home));
}

QList<UsageSource> findUsageSources(const UsageFolders& folders, const QString& agent) {
    QList<UsageSource> sources;
    const auto wants = [&agent](const char* name) { return agent.isEmpty() || agent == QLatin1StringView(name); };
    if (wants(kClaudeCode) && !folders.claude.isEmpty()) {
        addFiles(sources, {kClaudeCode, folders.claude, "*.jsonl", {}}, folders.claude, false);
    }
    // 封存時整個檔案搬到另一個資料夾，檔名不變 / Archiving moves the file to another folder under the same name.
    for (const QString& folder : folders.codex) {
        if (wants(kCodex) && !folder.isEmpty()) {
            addFiles(sources, {kCodex, folder, "*.jsonl", {}}, folder, true);
        }
    }
    for (const LogPlace& place : folders.others) {
        if (agent.isEmpty() || agent == place.agent) {
            addPlace(sources, place);
        }
    }
    if (wants(kCrush)) {
        addCrush(sources, folders.crushLists);
    }
    dropRewritten(sources);
    addKimiFolders(sources);
    addAntigravityParents(sources);
    return sources;
}

std::optional<LoggedUse> usedInLine(LogFormat format, QByteArrayView line, LogContext& context) {
    std::optional<LoggedUse> use;
    switch (format) {
        case LogFormat::Gemini:
            use = holds(line, "\"tokens\"") ? std::optional(geminiUse(parse(line))) : std::nullopt;
            break;
        case LogFormat::Copilot:
            use = copilotLine(line, context);
            break;
        case LogFormat::Qwen:
            use = qwenLine(line, context);
            break;
        case LogFormat::Kimi:
            use = kimiUse(line, context);
            break;
        case LogFormat::Pi:
            use = piLine(line, context);
            break;
        default:
            break;
    }
    return use && use->time.isValid() && (use->tokens.total() > 0 || use->cost) ? use : std::nullopt;
}

bool usedInWhole(const UsageSource& source, const QDateTime& from, QList<LoggedUse>& uses) {
    if (isDatabase(logFormat(source.agent))) {
        return usesInDatabase(source, from, uses);
    }
    const QJsonObject json = readJson(source.path, kMaxWholeBytes);
    if (logFormat(source.agent) == LogFormat::Droid) {
        const LoggedUse use = droidUse(json, source);
        if (use.tokens.total() > 0) {
            uses.append(use);
        }
        return !json.isEmpty();
    }
    const QJsonArray messages = json.value("messages").toArray();
    for (const QJsonValue& message : messages) {
        const LoggedUse use = geminiUse(message.toObject());
        if (use.tokens.total() > 0 && use.time.isValid() && (!from.isValid() || use.time >= from)) {
            uses.append(use);
        }
    }
    return !json.isEmpty();
}

LogPhase phaseOf(const UsageSource& source, const QString& conversation) {
    const LogFormat format = logFormat(source.agent);
    if (isDatabase(format)) {
        return phaseInDatabase(source, conversation);
    }
    if (source.isReadWhole()) {
        const QJsonObject last = format == LogFormat::Gemini ? readJson(source.path, kMaxWholeBytes).value("messages").toArray().last().toObject() : QJsonObject();
        return {geminiPhase(last), isoTime(last)};
    }
    static const QSet<LogFormat> told{LogFormat::Codex, LogFormat::Gemini, LogFormat::Copilot, LogFormat::Qwen, LogFormat::Pi};
    QFile file(source.path);
    if (!told.contains(format) || !file.open(QIODevice::ReadOnly) || !file.seek(std::max<qint64>(file.size() - kTailBytes, 0))) {
        return {};
    }
    const QByteArray tail = file.readAll();
    for (qsizetype end = tail.size(); end > 0;) {
        const qsizetype start = tail.lastIndexOf('\n', end - 1) + 1;
        const QByteArrayView line = QByteArrayView(tail).sliced(start, end - start);
        if (const std::optional<Phase> phase = phaseOfLine(format, line)) {
            return {phase, isoTime(parse(line))};
        }
        end = start - 1;
    }
    // 找不到就是很長的一輪還沒結束 / Without a sign, a long turn is still going on.
    return {file.size() > kTailBytes ? Phase::Working : Phase::Done, {}};
}

QList<LogHead> readHeads(const UsageSource& source) {
    if (isDatabase(logFormat(source.agent))) {
        return conversationsInDatabase(source);
    }
    LogHead head{source.conversation, source.folder, {}, false, source.modified};
    switch (logFormat(source.agent)) {
        case LogFormat::Codex: {
            const QJsonObject start = parse(firstLine(source.path)).value("payload").toObject();
            head = {start.value("id").toString(), start.value("cwd").toString(), {}, !start.value("parent_thread_id").toString().isEmpty(), source.modified};
            break;
        }
        case LogFormat::Copilot:
            head.folder = parse(firstLine(source.path)).value("data").toObject().value("context").toObject().value("cwd").toString();
            break;
        case LogFormat::Qwen:
        case LogFormat::Pi:
            head.folder = parse(firstLine(source.path)).value("cwd").toString();
            break;
        case LogFormat::Droid:
            // 用量與對話分成兩個檔案 / The usage and the conversation are in two files.
            head.folder = parse(firstLine(source.path.chopped(static_cast<qsizetype>(qstrlen(".settings.json"))) + QStringLiteral(".jsonl"))).value("cwd").toString();
            break;
        case LogFormat::Gemini:
            head.isChild = source.key.count(u'/') > 2;
            break;
        default:
            break;
    }
    head.folder = QDir::cleanPath(head.folder);
    return {head};
}

}  // namespace je
