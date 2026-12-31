#pragma once

#include "core/AgentLogs.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <functional>
#include <optional>

namespace je {

/// 訂閱方案的一個額度 / One limit of a subscription.
struct AgentLimit {
    QString agent;
    /// 同一個代理有好幾份額度時的名稱，例如哪一類模型 / What it is for when an agent has several, such as a kind of model.
    QString pool;
    int windowMinutes = 0;
    double usedPercent = 0;
    /// 還沒開始用的額度沒有重置時間 / A limit that has not been touched has no time of reset.
    QDateTime resetsAt;
    /// 代理什麼時候回報的 / When the agent reported it.
    QDateTime seen;
    /// 由 currentQuotas 計算，讓回報變舊時也會更新畫面。 / Computed by currentQuotas so ageing alone updates the display.
    bool stale = false;

    /// 還剩多少（0–100）/ What is left, from 0 to 100.
    double left() const { return qBound(0.0, 100 - usedPercent, 100.0); }
    bool operator==(const AgentLimit&) const = default;
};

/// 一個代理目前有效的額度，時間短的在前 / The limits of one agent that count now, the shortest window first.
struct AgentQuota {
    QString agent;
    QList<AgentLimit> windows;

    /// 剩最少的那個，它先擋住你 / The one with the least left, which stops you first.
    const AgentLimit& tightest() const;
    bool operator==(const AgentQuota&) const = default;
};

/// 同一個額度只留最新的回報，略過已經重置的，剩最少的代理在前
/// Keeps the newest report of each limit and leaves out those that have been reset. The agent with the least left comes first.
QList<AgentQuota> currentQuotas(const QList<AgentLimit>& limits, const QDateTime& now);

/// Codex 紀錄裡一則 token_count 帶著的 / What a token_count entry in Codex's log carries.
QList<AgentLimit> codexLimits(const QJsonObject& payload, const QDateTime& time);
/// Claude Code 存在自己狀態檔（.claude.json）裡的，只看額度那一段 / Those Claude Code keeps in its own state file (.claude.json). Only that part is looked at.
QList<AgentLimit> claudeOwnLimits(const QByteArray& state);
/// `agy usage --output-format json` 的回答 / The answer of `agy usage --output-format json`.
QList<AgentLimit> antigravityLimits(const QByteArray& answer, const QDateTime& now);

QList<AgentLimit> readLimits(const QString& file);
bool saveLimits(const QString& file, const QList<AgentLimit>& limits);

/// Claude Code 會重複回報相同的額度。上次回報還新時不必重寫檔案。
/// Claude Code may repeat the same limits. Skip duplicate writes while the previous report is fresh.
inline constexpr char kClaudeLimitsFile[] = "claude-limits.json";
inline constexpr char kAntigravityLimitsFile[] = "antigravity-limits.json";
bool recordClaudeLimits(const QString& file, const QByteArray& statusLine);
/// 貼進 Claude Code 設定檔的 statusLine；原本的指令接在後面，照樣收到同一份資料。Windows 路徑改寫成 Git Bash 也讀得懂的。
/// The statusLine for Claude Code's settings. The command that was there follows and still receives the same data. Its Windows paths are
/// written so that Git Bash can read them too.
QJsonObject claudeStatusLine(const QString& helper, const QJsonObject& current);
/// 這份 Claude Code 設定已經會把額度交給編輯器 / These settings of Claude Code already pass the limits on to the editor.
bool passesClaudeLimits(const QByteArray& settings);
/// 狀態列用來交出額度的輔助程式；沒接上或看不出來時是空的。
/// The helper that the status line passes the limits on with; empty when it is not connected or cannot be told.
QString claudeLimitsHelper(const QByteArray& settings);
/// 已經接上，而且那個輔助程式還在。編輯器搬走或刪掉後要重新接上。
/// Connected, and the helper is still there. After the editor was moved or deleted it has to be connected again.
bool receivesClaudeLimits(const QByteArray& settings);
/// 把編輯器接到設定檔的狀態列，其他內容一個字都不動。已經接在別的輔助程式時換成這一個。看不懂的檔案沒有答案
/// Connects the editor to the status line in the settings and leaves every other character alone. A status line that uses another helper
/// changes to this one. No answer for a file that cannot be understood.
std::optional<QByteArray> connectClaudeLimits(const QByteArray& settings, const QString& helper);

/// 從這台電腦上的檔案讀出所有額度。會讀檔，只在工作執行緒用；沒有變過的檔案不再讀。
/// Reads every limit from files on this computer. For a worker thread, since it reads files. Files that did not change are not read again.
class AgentLimitReader {
public:
    AgentLimitReader(UsageFolders folders, QString configFolder) : folders_(std::move(folders)), configFolder_(std::move(configFolder)) {}

    QList<AgentLimit> read(bool force = false);
    /// 這台電腦用過 Claude Code / Claude Code has been used on this computer.
    bool usesClaude() const;
    /// Claude Code 的狀態列已經接上編輯器 / Claude Code's status line is connected to the editor.
    bool isClaudeConnected() const;

private:
    struct Known {
        qint64 size = -1;
        qint64 modified = 0;
        QList<AgentLimit> limits;
    };
    /// @param onlyGrows 沒有額度就是沒有，不是正好在改寫 / Nothing in it means nothing, rather than that it is just being rewritten.
    /// @return 裡面有沒有額度 / Whether there are limits in it.
    bool add(QList<AgentLimit>& limits, const QString& path, const std::function<QList<AgentLimit>(const QString&)>& parse, bool onlyGrows = false);

    UsageFolders folders_;
    QString configFolder_;
    QHash<QString, Known> known_;
};

}  // namespace je
