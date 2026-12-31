#pragma once

#include "core/AgentSessions.h"
#include "core/ModelPrices.h"

#include <QByteArrayView>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

inline constexpr char kClaudeCode[] = "Claude Code";
inline constexpr char kCodex[] = "Codex";
inline constexpr char kGemini[] = "Gemini CLI";
inline constexpr char kAntigravity[] = "Antigravity CLI";
inline constexpr char kCopilot[] = "Copilot CLI";
inline constexpr char kOpenCode[] = "OpenCode";
inline constexpr char kKilo[] = "Kilo CLI";
inline constexpr char kQwen[] = "Qwen Code";
inline constexpr char kKimi[] = "Kimi CLI";
inline constexpr char kPi[] = "Pi";
inline constexpr char kDroid[] = "Droid";
inline constexpr char kGoose[] = "Goose";
inline constexpr char kCrush[] = "Crush";

/// 代理怎麼記錄用量。None 表示它不把用量留在這台電腦上，或沒有可靠的寫法
/// How an agent records what it used. None means that it leaves nothing on this computer, or nothing that can be relied on.
enum class LogFormat { None, Claude, Codex, Gemini, Copilot, Qwen, Kimi, Pi, Droid, Antigravity, OpenCode, Goose, Crush };
LogFormat logFormat(const QString& agent);

/// 代理自己留在這台電腦上的一個紀錄檔 / One log that an agent keeps on this computer.
struct UsageSource {
    QString agent;
    /// 搬動後仍然認得出來 / Still recognized after it was moved.
    QString key;
    QString path;
    qint64 size = 0;
    /// 檔案的修改時間；Codex 的不可信，用最後一筆的時間 / The file's modification time. Codex's cannot be trusted, so there it is the time of the last entry.
    qint64 modified = 0;
    /// 從檔名就看得出來的對話，子代理算在上層的對話裡。空的表示要讀內容，或裡面有很多段
    /// The conversation as the file's name tells it, where a sub-agent counts for the one that started it. Empty when only the content tells,
    /// or when there are many in it.
    QString conversation;
    /// 內容裡沒有寫的專案資料夾 / The project's folder, where the content does not say.
    QString folder;

    /// 每次整個重看，不是一行一行接著讀 / Looked at as a whole each time, rather than line by line from where it stopped.
    bool isReadWhole() const;
};

/// 某一種代理的紀錄放在哪裡 / Where the logs of one agent are.
struct LogPlace {
    QString agent;
    QString folder;
    QString names;
    /// 只看每個子資料夾底下的這一個，其他的不是紀錄 / Only this folder below each of its folders is looked at. The rest are not logs.
    QString inside;
};

struct UsageFolders {
    QString claude;
    QStringList codex;
    QList<LogPlace> others;
    /// Crush 把紀錄放在每個專案裡，這裡列出有哪些 / Crush keeps its records inside each project, and these files list them.
    QStringList crushLists;
    /// Claude Code 記著自己狀態的檔案 / The file in which Claude Code keeps its own state.
    QString claudeState;
    /// 使用者的 Claude Code 設定，狀態列在裡面 / The user's settings of Claude Code, with its status line.
    QString claudeSettings;

    /// 照代理自己的規則：它們的環境變數，沒有設定就在家目錄
    /// By the agents' own rules: their environment variables, or the home folder without them.
    static UsageFolders of(const QProcessEnvironment& environment, const QString& home);
    /// 這台電腦的。JEDITOR_AGENT_HOME 換掉家目錄，測試與量測才不會讀到使用者的紀錄
    /// Those of this computer. JEDITOR_AGENT_HOME replaces the home folder, so that tests and measurements never read the user's logs.
    static UsageFolders ofThisComputer();
};
/// 所有的紀錄檔；給了 agent 就只找它的 / Every log, or only those of agent.
QList<UsageSource> findUsageSources(const UsageFolders& folders, const QString& agent = {});

/// 紀錄裡的一次請求，或到目前為止的總數 / One request in a log, or a running total.
struct LoggedUse {
    /// 同一次請求可能記了好幾次，最後一次才算 / The same request may be logged several times, and the last one counts.
    QString id;
    QDateTime time;
    QString model;
    RequestTokens tokens;
    /// 代理自己算好的美元 / US dollars as the agent worked them out.
    std::optional<double> cost;
    QString folder;
    QString conversation;
    /// 是這段對話到目前為止的總數，不是一次請求 / What the conversation adds up to so far, rather than one request.
    bool isRunningTotal = false;
};

/// 前面幾行說過、後面的行不再重複的事 / What earlier lines said and later ones do not repeat.
struct LogContext {
    QString folder;
    QString model;
    /// 比這更早的是從別的對話抄來的 / What is older was copied from another conversation.
    QDateTime begins;
};
/// 一行一行的紀錄裡，這一行用掉的；Claude Code 與 Codex 由 UsageLog 自己讀
/// What this line of a log used, for logs written line by line. UsageLog reads those of Claude Code and Codex itself.
std::optional<LoggedUse> usedInLine(LogFormat format, QByteArrayView line, LogContext& context);
/// 整個重看的紀錄裡，from 之後用掉的；沒有 from 就是全部。累計的總數不看 from
/// What a log that is read whole says was used after from, or ever without one. Running totals are given whatever from is.
/// @return 讀不到，或代理正在改寫它時是 false / False when it cannot be read, or while the agent is rewriting it.
bool usedInWhole(const UsageSource& source, const QDateTime& from, QList<LoggedUse>& uses);

struct LogPhase {
    std::optional<AgentSession::Phase> phase;
    QDateTime since;
};
/// 紀錄裡的一段對話 / One conversation in a log.
struct LogHead {
    QString conversation;
    QString folder;
    QString title;
    /// 由別的代理啟動 / Started by another agent.
    bool isChild = false;
    qint64 modified = 0;
};
/// 新的在前；大部分的紀錄只有一段 / The newest first. Most logs hold only one.
QList<LogHead> readHeads(const UsageSource& source);
/// 從紀錄的結尾看代理在做什麼；看不出來的格式沒有答案 / What the agent is doing, from the end of its log. No answer for formats that do not tell.
LogPhase phaseOf(const UsageSource& source, const QString& conversation);

}  // namespace je
