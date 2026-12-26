#include "core/AgentConversations.h"

#include "core/AgentStores.h"
#include "core/LaunchRequest.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace je {

namespace {

// 標題在開頭找不到就算了，紀錄可能有好幾百 MB / Not found near the start means no title, as a log can hold hundreds of megabytes.
constexpr qint64 kHeadBytes = 1024 * 1024;
// 代理每隔一陣子就再寫一次標題 / The agent writes the title again every now and then.
constexpr qint64 kTailBytes = 128 * 1024;
constexpr qint64 kMaxIndexBytes = 8 * 1024 * 1024;
constexpr qint64 kMaxOldBytes = 32 * 1024 * 1024;
constexpr qsizetype kMaxTitle = 160;

struct Resume {
    const char* agent;
    const char* command;
};
constexpr std::array kResumes{
    Resume{kClaudeCode, "claude --resume %1"},   Resume{kCodex, "codex resume %1"},
    Resume{kGemini, "gemini --resume %1"},       Resume{kAntigravity, "agy --conversation %1"},
    Resume{kCopilot, "copilot --resume=%1"},     Resume{kOpenCode, "opencode --session %1"},
    Resume{kKilo, "kilo --session %1"},          Resume{kQwen, "qwen --resume %1"},
    Resume{kKimi, "kimi --session %1"},          Resume{kPi, "pi --session %1"},
    Resume{kDroid, "droid --resume %1"},         Resume{kGoose, "goose session --resume --session-id %1"},
    Resume{kCrush, "crush --session %1"},
};

QJsonObject parse(const QByteArray& line) {
    return QJsonDocument::fromJson(line).object();
}

QString titleFrom(const QString& text) {
    return text.left(kMaxTitle * 4).simplified().left(kMaxTitle);
}

/// 內容可能是一段文字，也可能是好幾塊 / The content is either a text or made of parts.
QString textOf(const QJsonValue& content) {
    if (content.isString()) {
        return content.toString();
    }
    const QJsonArray parts = content.toArray();
    for (const QJsonValue& part : parts) {
        if (const QString text = part.toObject().value("text").toString(); !text.isEmpty()) {
            return text;
        }
    }
    return {};
}

/// 代理自己加進去的說明不是使用者說的話 / What the agent added by itself is not what the user said.
bool isTyped(const QString& text) {
    const QString start = text.left(kMaxTitle).trimmed();
    return !start.isEmpty() && !start.startsWith(u'<') && !start.startsWith(u'#');
}

/// 這一行是使用者說的話時，說了什麼 / What the user said, if this line is something the user said.
QString promptIn(LogFormat format, const QByteArray& line) {
    if (!line.contains("\"user") && !line.contains("\"TurnBegin\"")) {
        return {};
    }
    const QJsonObject json = parse(line);
    const QString type = json.value("type").toString();
    QString text;
    switch (format) {
        case LogFormat::Claude:
            text = type == u"user" && !json.value("isMeta").toBool() ? textOf(json.value("message").toObject().value("content")) : QString();
            break;
        case LogFormat::Codex: {
            const QJsonObject payload = json.value("payload").toObject();
            text = payload.value("role").toString() == u"user" ? textOf(payload.value("content")) : QString();
            break;
        }
        case LogFormat::Gemini:
            text = type == u"user" ? textOf(json.value("content")) : QString();
            break;
        case LogFormat::Copilot:
            text = type == u"user.message" ? json.value("data").toObject().value("content").toString() : QString();
            break;
        case LogFormat::Qwen:
            text = type == u"user" ? textOf(json.value("message").toObject().value("parts")) : QString();
            break;
        case LogFormat::Kimi: {
            const QJsonObject message = json.value("message").toObject();
            text = message.value("type").toString() == u"TurnBegin" ? textOf(message.value("payload").toObject().value("user_input")) : QString();
            break;
        }
        case LogFormat::Pi:
        case LogFormat::Droid: {
            const QJsonObject message = json.value("message").toObject();
            text = message.value("role").toString() == u"user" ? textOf(message.value("content")) : QString();
            break;
        }
        default:
            break;
    }
    return isTyped(text) ? titleFrom(text) : QString();
}

/// 內容分好幾塊時取最後一塊文字；想法不算 / The last text of a content made of parts, leaving thoughts out.
QString lastTextOf(const QJsonValue& content) {
    if (content.isString()) {
        return content.toString();
    }
    const QJsonArray parts = content.toArray();
    for (qsizetype i = parts.size(); i-- > 0;) {
        const QJsonObject each = parts.at(i).toObject();
        if (const QString text = each.value("text").toString().trimmed(); !text.isEmpty() && !each.value("thought").toBool()) {
            return text;
        }
    }
    return {};
}

/// 這一行是代理說的話時，說了什麼 / What the agent said, if this line is something it said.
QString answerIn(LogFormat format, const QJsonObject& json) {
    const QString type = json.value("type").toString();
    const QJsonObject message = json.value("message").toObject();
    switch (format) {
        case LogFormat::Claude:
            return type == u"assistant" && !json.value("isSidechain").toBool() ? lastTextOf(message.value("content")) : QString();
        case LogFormat::Codex: {
            const QJsonObject payload = json.value("payload").toObject();
            return payload.value("type").toString() == u"agent_message" ? payload.value("message").toString()
                   : payload.value("role").toString() == u"assistant"   ? lastTextOf(payload.value("content"))
                                                                        : QString();
        }
        case LogFormat::Gemini:
            return type == u"gemini" ? lastTextOf(json.value("content")) : QString();
        case LogFormat::Copilot:
            return type == u"assistant.message" ? json.value("data").toObject().value("content").toString() : QString();
        case LogFormat::Qwen:
            return type == u"assistant" ? lastTextOf(message.value("parts")) : QString();
        case LogFormat::Pi:
            return message.value("role").toString() == u"assistant" ? lastTextOf(message.value("content")) : QString();
        default:
            return {};
    }
}

/// 從檔案開頭往下看，直到 take 說夠了 / Looks at the lines from the start until take has seen enough.
template <typename Take>
void eachLine(const QString& path, const Take& take) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    while (!file.atEnd() && file.pos() < kHeadBytes) {
        if (take(file.readLine(kHeadBytes))) {
            return;
        }
    }
}

QString firstPrompt(LogFormat format, const QString& path) {
    QString title;
    eachLine(path, [&](const QByteArray& line) {
        title = promptIn(format, line);
        return !title.isEmpty();
    });
    return title;
}

/// 使用者自己取的名稱比代理取的優先 / A name that the user gave comes before the agent's.
QString claudeTitle(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || !file.seek(std::max<qint64>(file.size() - kTailBytes, 0))) {
        return {};
    }
    const QByteArray tail = file.readAll();
    for (const auto& [kind, name] : {std::pair("\"type\":\"custom-title\"", "customTitle"), std::pair("\"type\":\"ai-title\"", "aiTitle")}) {
        if (const qsizetype at = tail.lastIndexOf(kind); at >= 0) {
            const qsizetype start = tail.lastIndexOf('\n', at) + 1;
            const qsizetype end = tail.indexOf('\n', at);
            const QString title = titleFrom(parse(tail.sliced(start, (end < 0 ? tail.size() : end) - start)).value(QLatin1StringView(name)).toString());
            if (!title.isEmpty()) {
                return title;
            }
        }
    }
    return {};
}

/// 只有中繼資料的，以及由程式執行一次就結束的，都不是對話 / Neither those that hold only facts about themselves nor one-off runs started by a
/// program are conversations.
std::optional<PastConversation> claudeConversation(const UsageSource& source) {
    // 子代理的紀錄在更深一層 / The logs of sub-agents are one level deeper.
    if (source.key.count(u'/') != 1) {
        return std::nullopt;
    }
    PastConversation found{source.agent, source.conversation, source.conversation, {}, {}, source.modified};
    bool isProgram = false;
    eachLine(source.path, [&](const QByteArray& line) {
        if (found.folder.isEmpty() && line.contains("\"cwd\":\"")) {
            const QJsonObject json = parse(line);
            found.folder = QDir::cleanPath(json.value("cwd").toString());
            isProgram = json.value("entrypoint").toString().startsWith(u"sdk");
        }
        if (found.title.isEmpty()) {
            found.title = promptIn(LogFormat::Claude, line);
        }
        return isProgram || (!found.folder.isEmpty() && !found.title.isEmpty());
    });
    if (found.folder.isEmpty() || isProgram) {
        return std::nullopt;
    }
    if (const QString title = claudeTitle(source.path); !title.isEmpty()) {
        found.title = title;
    }
    return found;
}

/// 由程式執行的那些，Codex 自己的清單也不列 / Those run by a program are not in Codex's own list either.
bool isCodexProgram(const QString& path) {
    bool isProgram = false;
    eachLine(path, [&isProgram](const QByteArray& line) {
        const QJsonValue source = parse(line).value("payload").toObject().value("source");
        isProgram = source.isObject() || source.toString() == u"exec";
        return true;
    });
    return isProgram;
}

/// 檔名只有代號的前八碼 / The file's name holds only the first eight characters of the id.
QString geminiId(const UsageSource& source) {
    QString id;
    eachLine(source.path, [&id](const QByteArray& line) {
        id = parse(line).value("sessionId").toString();
        return true;
    });
    return id;
}

/// 舊版整段寫成一個 JSON / Older versions wrote it all as one JSON file.
void readOldGemini(PastConversation& found, const QString& path) {
    QFile file(path);
    if (file.size() > kMaxOldBytes || !file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject json = parse(file.readAll());
    found.resumeId = json.value("sessionId").toString();
    const QJsonArray messages = json.value("messages").toArray();
    const auto first = std::find_if(messages.cbegin(), messages.cend(), [](const QJsonValue& message) {
        return message.toObject().value("type").toString() == u"user" && isTyped(textOf(message.toObject().value("content")));
    });
    found.title = first == messages.cend() ? QString() : titleFrom(textOf(first->toObject().value("content")));
}

QList<PastConversation> conversationsIn(const UsageSource& source) {
    const LogFormat format = logFormat(source.agent);
    if (format == LogFormat::Antigravity) {
        QList<PastConversation> all;
        const QList<LogHead> heads = antigravityConversations(source.path);
        for (const LogHead& head : heads) {
            all.append({source.agent, head.conversation, head.conversation, head.folder, titleFrom(head.title), head.modified});
        }
        return all;
    }
    if (format == LogFormat::Claude) {
        const std::optional<PastConversation> found = claudeConversation(source);
        return found ? QList{*found} : QList<PastConversation>();
    }
    if (format == LogFormat::Codex && isCodexProgram(source.path)) {
        return {};
    }
    QList<PastConversation> all;
    const QList<LogHead> heads = readHeads(source);
    for (const LogHead& head : heads) {
        if (head.isChild || head.conversation.isEmpty()) {
            continue;
        }
        PastConversation found{source.agent, head.conversation, head.conversation, head.folder == u"." ? QString() : head.folder, titleFrom(head.title), head.modified};
        if (format == LogFormat::Gemini && source.isReadWhole()) {
            readOldGemini(found, source.path);
        } else if (format == LogFormat::Gemini) {
            found.resumeId = geminiId(source);
        }
        if (found.title.isEmpty() && heads.size() == 1) {
            const bool isSplit = format == LogFormat::Droid;
            found.title = firstPrompt(format, isSplit ? source.path.chopped(static_cast<qsizetype>(qstrlen(".settings.json"))) + QStringLiteral(".jsonl") : source.path);
        }
        all.append(found);
    }
    return all;
}

/// Codex 把取好的名稱另外記在一個檔案，後面的取代前面的 / Codex keeps the names in a file of their own, where later lines replace earlier ones.
QHash<QString, QString> codexNames(const UsageFolders& folders) {
    QHash<QString, QString> names;
    if (folders.codex.isEmpty()) {
        return names;
    }
    QFile file(QFileInfo(folders.codex.first()).dir().filePath(QStringLiteral("session_index.jsonl")));
    if (file.size() > kMaxIndexBytes || !file.open(QIODevice::ReadOnly)) {
        return names;
    }
    while (!file.atEnd()) {
        const QJsonObject json = parse(file.readLine());
        names.insert(json.value("id").toString(), json.value("thread_name").toString());
    }
    return names;
}

/// Antigravity 每段對話一個資料庫，但清單在同一個檔案裡，看那一個就好
/// Antigravity has a database for each conversation, yet lists them all in one file, so only that one is looked at.
void useSummaries(QList<UsageSource>& sources) {
    QHash<QString, UsageSource> lists;
    sources.removeIf([&lists](const UsageSource& source) {
        if (logFormat(source.agent) != LogFormat::Antigravity) {
            return false;
        }
        const QString path = antigravitySummariesOf(source);
        if (!lists.contains(path)) {
            const QFileInfo file(path);
            const QFileInfo pending(path + QStringLiteral("-wal"));
            const QDateTime last = std::max(file.lastModified(QTimeZone::UTC), pending.exists() ? pending.lastModified(QTimeZone::UTC) : QDateTime());
            lists.insert(path, {source.agent, path, path, file.size() + pending.size(), last.toMSecsSinceEpoch(), {}, {}});
        }
        return true;
    });
    sources.append(lists.values());
}

}  // namespace

QString resumeCommand(const QString& agent, const QString& id) {
    // 代號來自檔案，不能讓它變成別的參數 / The id comes from a file and must not turn into other options.
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9_.-]{0,127}$"));
    const auto found = std::find_if(kResumes.cbegin(), kResumes.cend(), [&agent](const Resume& each) { return agent == QLatin1StringView(each.agent); });
    return found == kResumes.cend() || !valid.match(id).hasMatch() ? QString() : QString::fromLatin1(found->command).arg(id);
}

QString lastAnswer(const UsageSource& source) {
    const LogFormat format = logFormat(source.agent);
    QFile file(source.path);
    if (source.isReadWhole() || !file.open(QIODevice::ReadOnly) || !file.seek(std::max<qint64>(file.size() - kTailBytes, 0))) {
        return {};
    }
    const QByteArray tail = file.readAll();
    for (qsizetype end = tail.size(); end > 0;) {
        const qsizetype start = tail.lastIndexOf('\n', end - 1) + 1;
        const QByteArray line = tail.sliced(start, end - start);
        if (const QString answer = answerIn(format, parse(line)); !answer.isEmpty()) {
            // 只看開頭，標記只會占位置 / Only the start is shown, where marks just take up room.
            return titleFrom(QString(answer.left(kMaxTitle * 4)).remove(QStringLiteral("**")).remove(u'`'));
        }
        // 使用者後來又說了話，之前的回答就不是對這件事的 / The user said something since, so an earlier answer is not about that.
        if (!promptIn(format, line).isEmpty()) {
            return {};
        }
        end = start - 1;
    }
    return {};
}

QList<PastConversation> ConversationReader::read(const QString& root, const std::atomic_bool& cancelled) {
    QList<UsageSource> sources = findUsageSources(folders_);
    useSummaries(sources);
    std::sort(sources.begin(), sources.end(), [](const UsageSource& a, const UsageSource& b) { return a.modified > b.modified; });
    const QHash<QString, QString> names = codexNames(folders_);
    QList<PastConversation> all;
    QSet<QString> listed;
    for (const UsageSource& source : std::as_const(sources)) {
        if (cancelled) {
            break;
        }
        Known& known = known_[source.path];
        if (known.modified != source.modified || known.size != source.size) {
            known = {source.modified, source.size, conversationsIn(source)};
        }
        for (const PastConversation& each : std::as_const(known.conversations)) {
            // 同一段對話可能有好幾個檔案，例如封存過的 / One conversation may have several files, such as an archived one.
            if (listed.contains(each.agent + each.conversation) || (!root.isEmpty() && !belongsToProject(each.folder, root))) {
                continue;
            }
            listed.insert(each.agent + each.conversation);
            all.append(each);
            // 名稱在別的檔案裡，會自己變 / The names are in another file and change on their own.
            if (const QString name = names.value(each.conversation); !name.isEmpty()) {
                all.last().title = titleFrom(name);
            }
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const PastConversation& a, const PastConversation& b) { return a.modified > b.modified; });
    return all.mid(0, kMaxListed);
}

}  // namespace je
