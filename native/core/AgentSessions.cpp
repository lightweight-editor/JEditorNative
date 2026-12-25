#include "core/AgentSessions.h"

#include "core/LaunchRequest.h"
#include "core/ProcessTree.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <utility>

namespace je {

namespace {

constexpr qint64 kMaxFileBytes = 64 * 1024;
constexpr qsizetype kMaxMessage = 300;
constexpr int kHashLength = 16;
constexpr int kLockMs = 1000;
constexpr int kHookSeconds = 10;
// 超過這麼久沒有消息，多半是代理被直接關掉了 / Silence for this long most likely means the agent was simply closed.
constexpr qint64 kForgetAfterSeconds = 12 * 60 * 60;
constexpr char16_t kFirstBraille = 0x2800;
constexpr char16_t kLastBraille = 0x28FF;
constexpr char kTerminalPrefix[] = "terminal:";
constexpr char kSeenName[] = "/seen";
constexpr qsizetype kMaxSeen = 200;
constexpr std::array<const char*, 3> kPhases{"working", "waiting", "done"};

QString fileOf(const QString& folder, const QString& id) {
    const QByteArray digest = QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex().left(kHashLength);
    return QStringLiteral("%1/%2.json").arg(folder, QString::fromLatin1(digest));
}

bool terminalIsGone(const QString& terminal) {
    const qsizetype dash = terminal.indexOf(u'-');
    return dash > 0 && !processRuns(terminal.left(dash).toLongLong());
}

std::optional<AgentSession> readSession(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes) {
        return std::nullopt;
    }
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    const auto phase = std::find(kPhases.cbegin(), kPhases.cend(), json.value("phase").toString().toStdString());
    const qint64 since = json.value("since").toInteger();
    if (json.value("id").toString().isEmpty() || phase == kPhases.cend() || since <= 0) {
        return std::nullopt;
    }
    return AgentSession{json.value("id").toString(), json.value("agent").toString(), json.value("folder").toString(), json.value("terminal").toString(),
                        static_cast<AgentSession::Phase>(phase - kPhases.cbegin()), json.value("message").toString(), QDateTime::fromMSecsSinceEpoch(since, QTimeZone::UTC)};
}

bool writeSession(const QString& folder, const AgentSession& session) {
    const QJsonObject json{{"id", session.id}, {"agent", session.agent}, {"folder", session.folder}, {"terminal", session.terminal},
                           {"phase", QString::fromLatin1(kPhases[static_cast<std::size_t>(session.phase)])}, {"message", session.message},
                           {"since", session.since.toMSecsSinceEpoch()}};
    QSaveFile file(fileOf(folder, session.id));
    const QByteArray content = QJsonDocument(json).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.commit();
}

/// 這個事件之後的狀態；空的表示不改 / The phase after this event, or nothing when it stays as it is.
std::optional<AgentSession::Phase> phaseAfter(const QJsonObject& event, const std::optional<AgentSession>& before) {
    using Phase = AgentSession::Phase;
    const QString name = event.value("hook_event_name").toString();
    if (name == u"UserPromptSubmit") {
        return Phase::Working;
    }
    // 工具做完表示你已經回答了。它在背景送出，可能比「做完」晚到，所以不能把做完的改回工作中
    // A finished tool means that you have answered. It is sent in the background and may arrive after the end of the turn, so it
    // never turns a finished agent back into a working one.
    if (name.startsWith(u"PostToolUse")) {
        return before && before->phase == Phase::Waiting ? std::optional(Phase::Working) : std::nullopt;
    }
    // PreToolUse 只登記了會停下來問人的工具 / PreToolUse is registered only for the tools that stop to ask a person.
    if (name == u"PermissionRequest" || name == u"PreToolUse" || name == u"Elicitation") {
        return Phase::Waiting;
    }
    if (name == u"Notification") {
        const QString type = event.value("notification_type").toString();
        return type == u"permission_prompt" || type.startsWith(u"elicitation_dialog") || type == u"elicitation_url_dialog" ? std::optional(Phase::Waiting) : std::nullopt;
    }
    return name == u"Stop" || name == u"StopFailure" || name == u"Interrupt" ? std::optional(Phase::Done) : std::nullopt;
}

QString messageOf(const QJsonObject& event) {
    if (const QString message = event.value("message").toString(); !message.isEmpty()) {
        return message.simplified().left(kMaxMessage);
    }
    return event.value("tool_name").toString().left(kMaxMessage);
}

QJsonObject statusHooks(const QJsonObject& handler) {
    QJsonObject background = handler;
    // 每次用工具都會觸發，不能讓代理等它 / This one fires for every tool, so the agent must not wait for it.
    background.insert("async", true);
    const auto group = [](const QJsonObject& each, const QString& matcher = {}) {
        QJsonObject entry{{"hooks", QJsonArray{each}}};
        if (!matcher.isEmpty()) {
            entry.insert("matcher", matcher);
        }
        return QJsonArray{entry};
    };
    QJsonObject hooks;
    for (const char* event : {"UserPromptSubmit", "PermissionRequest", "Stop", "Interrupt", "SessionEnd"}) {
        hooks.insert(QLatin1StringView(event), group(handler));
    }
    hooks.insert("PostToolUse", group(background));
    return hooks;
}

}  // namespace

bool recordAgentEvent(const QString& folder, const QByteArray& json, const QString& agent, const QString& terminal) {
    const QJsonObject event = QJsonDocument::fromJson(json).object();
    const QString id = event.value("session_id").toString();
    const QString cwd = event.value("cwd").toString();
    if (id.isEmpty() || cwd.isEmpty() || !QDir().mkpath(folder)) {
        return false;
    }
    const QString path = fileOf(folder, id);
    // 同一個代理的事件可能同時到 / Events of one agent may arrive at the same time.
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(kLockMs)) {
        return false;
    }
    if (event.value("hook_event_name").toString() == u"SessionEnd") {
        return !QFileInfo::exists(path) || QFile::remove(path);
    }
    const std::optional<AgentSession> before = readSession(path);
    const std::optional<AgentSession::Phase> phase = phaseAfter(event, before);
    if (!phase) {
        return true;
    }
    AgentSession after{id, agent, QDir::cleanPath(cwd), terminal, *phase, *phase == AgentSession::Phase::Waiting ? messageOf(event) : QString(), QDateTime::currentDateTimeUtc()};
    if (before && before->phase == after.phase && after.phase != AgentSession::Phase::Working) {
        after.since = before->since;
        // 稍後的通知往往比第一次說得清楚 / A later notification often says more than the first event did.
        after.message = after.message.isEmpty() ? before->message : after.message;
    }
    return (before && *before == after) || writeSession(folder, after);
}

bool saveTerminalAgent(const QString& folder, const AgentSession& session) {
    AgentSession saved = session;
    saved.id = QLatin1StringView(kTerminalPrefix) + session.terminal;
    saved.message = session.message.simplified().left(kMaxMessage);
    return QDir().mkpath(folder) && writeSession(folder, saved);
}

void forgetTerminalAgents(const QString& folder, const QString& terminal) {
    for (const QFileInfo& file : QDir(folder).entryInfoList({QStringLiteral("*.json")}, QDir::Files)) {
        const std::optional<AgentSession> session = readSession(file.absoluteFilePath());
        if (session && !terminal.isEmpty() && session->terminal == terminal) {
            QFile::remove(file.absoluteFilePath());
        }
    }
}

bool AgentSession::reportsItself() const {
    return !id.startsWith(QLatin1StringView(kTerminalPrefix));
}

QString AgentSession::turn() const {
    // 同一個代理由終端機與它的紀錄看出來時代號不同，終端機的名稱才一樣
    // The id differs between what the terminal and the agent's log tell about one agent, while the name of the terminal is the same.
    return (terminal.isEmpty() ? id : terminal) + u'@' + QString::number(since.toMSecsSinceEpoch());
}

QString agentTerminalName(int number) {
    return QStringLiteral("%1-%2").arg(QCoreApplication::applicationPid()).arg(number);
}

QList<AgentSession> readAgentSessions(const QString& folder) {
    QList<AgentSession> sessions;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const QFileInfo& file : QDir(folder).entryInfoList({QStringLiteral("*.json")}, QDir::Files)) {
        const std::optional<AgentSession> session = readSession(file.absoluteFilePath());
        if (!session || file.lastModified(QTimeZone::UTC).secsTo(now) > kForgetAfterSeconds || terminalIsGone(session->terminal)) {
            QFile::remove(file.absoluteFilePath());
        } else {
            sessions.append(*session);
        }
    }
    const QList<AgentSession> all = sessions;
    sessions.removeIf([&all](const AgentSession& session) {
        return !session.reportsItself() && std::any_of(all.cbegin(), all.cend(), [&session](const AgentSession& other) {
                   return other.terminal == session.terminal && other.id != session.id;
               });
    });
    return sessions;
}

QList<AgentSession> agentsInProject(const QList<AgentSession>& sessions, const QString& root) {
    using Phase = AgentSession::Phase;
    QList<AgentSession> found;
    std::copy_if(sessions.cbegin(), sessions.cend(), std::back_inserter(found), [&root](const AgentSession& session) { return belongsToProject(session.folder, root); });
    const auto rank = [](Phase phase) { return phase == Phase::Waiting ? 0 : phase == Phase::Done ? 1 : 2; };
    std::sort(found.begin(), found.end(), [&rank](const AgentSession& a, const AgentSession& b) {
        return std::pair(rank(a.phase), b.since) < std::pair(rank(b.phase), a.since);
    });
    return found;
}

QList<AgentSession> agentsThatNeedYou(QList<AgentSession> sessions, const QStringList& seen) {
    using Phase = AgentSession::Phase;
    sessions.removeIf([&seen](const AgentSession& each) { return each.phase == Phase::Working || (each.phase == Phase::Done && seen.contains(each.turn())); });
    std::stable_sort(sessions.begin(), sessions.end(), [](const AgentSession& a, const AgentSession& b) {
        return std::pair(a.phase == Phase::Done, a.since) < std::pair(b.phase == Phase::Done, b.since);
    });
    return sessions;
}

std::optional<AgentSession> nextAgent(const QList<AgentSession>& queue, const QString& last) {
    if (queue.isEmpty()) {
        return std::nullopt;
    }
    const auto found = std::find_if(queue.cbegin(), queue.cend(), [&last](const AgentSession& each) { return each.turn() == last; });
    return found == queue.cend() || std::next(found) == queue.cend() ? queue.constFirst() : *std::next(found);
}

QStringList readSeenTurns(const QString& folder) {
    QFile file(folder + QLatin1StringView(kSeenName));
    return file.open(QIODevice::ReadOnly) && file.size() <= kMaxFileBytes ? QString::fromUtf8(file.readAll()).split(u'\n', Qt::SkipEmptyParts) : QStringList();
}

bool addSeenTurns(const QString& folder, const QStringList& turns) {
    const QString path = folder + QLatin1StringView(kSeenName);
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!QDir().mkpath(folder) || !lock.tryLock(kLockMs)) {
        return false;
    }
    QStringList seen = readSeenTurns(folder);
    for (const QString& turn : turns) {
        seen.removeAll(turn);
        seen.append(turn);
    }
    const QByteArray content = seen.last(std::min(seen.size(), kMaxSeen)).join(u'\n').toUtf8();
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.commit();
}

bool titleShowsWork(QStringView title) {
    return !title.isEmpty() && title.front() >= QChar(kFirstBraille) && title.front() <= QChar(kLastBraille);
}

QString titleWithoutStatus(const QString& title) {
    constexpr QChar kStar(0x2733);
    return titleShowsWork(title) || title.startsWith(kStar) ? title.mid(1).trimmed() : title;
}

bool TerminalAgent::change(std::optional<AgentSession::Phase> phase, const QString& message) {
    if (phase == phase_ && message == message_) {
        return false;
    }
    phase_ = phase;
    message_ = message;
    return true;
}

bool TerminalAgent::titleChanged(const QString& title) {
    const bool busy = titleShowsWork(title);
    if (busy == busy_) {
        return false;
    }
    busy_ = busy;
    known_ = true;
    if (busy) {
        return change(AgentSession::Phase::Working);
    }
    // 停下來之前要求過注意，就還在等你 / It asked for attention before it stopped, so it is still waiting for you.
    return phase_ == AgentSession::Phase::Working && change(AgentSession::Phase::Done);
}

bool TerminalAgent::attention(const QString& text) {
    if (text.isEmpty() && !known_) {
        return false;
    }
    known_ = true;
    // 做完之後的通知只是在說它做完了 / A notification after the end only says that it has finished.
    return phase_ != AgentSession::Phase::Done && change(AgentSession::Phase::Waiting, text);
}

bool TerminalAgent::submitted() {
    return phase_ != AgentSession::Phase::Working && change(busy_ ? std::optional(AgentSession::Phase::Working) : std::nullopt);
}

QJsonObject claudeStatusHooks(const QString& helper) {
    const QJsonObject handler{{"type", "command"}, {"command", helper}, {"args", QJsonArray{"--agent-event", "Claude Code"}}, {"timeout", kHookSeconds}};
    QJsonObject hooks = statusHooks(handler);
    // 這兩個工具會停下來問人，但不是權限確認 / These tools stop to ask a person without being a permission request.
    hooks.insert("PreToolUse", QJsonArray{QJsonObject{{"matcher", "AskUserQuestion|ExitPlanMode"}, {"hooks", QJsonArray{handler}}}});
    for (const char* event : {"Notification", "Elicitation", "StopFailure"}) {
        hooks.insert(QLatin1StringView(event), QJsonArray{QJsonObject{{"hooks", QJsonArray{handler}}}});
    }
    return QJsonObject{{"hooks", hooks}};
}

QJsonObject codexStatusHooks(const QString& helper) {
    // Codex 的 command 是一行指令；沒有空白就不加引號，各種殼層才都讀得懂
    // Codex takes a command line. Without spaces no quotes are added, so that every shell can read it.
    const QString program = helper.contains(u' ') ? u'"' + helper + u'"' : helper;
    QJsonObject hooks = statusHooks({{"type", "command"}, {"command", program + QStringLiteral(" --agent-event Codex")}, {"timeout", kHookSeconds}});
    return QJsonObject{{"hooks", hooks}};
}

}  // namespace je
