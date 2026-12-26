#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <optional>

namespace je {

/// 一個 AI 代理目前的狀態。每個代理一個小檔案，放在設定資料夾的 agents/，別的視窗、別的行程，以及編輯器外的終端機都用同一份。
/// What an AI agent is doing. Each has a small file in agents/ in the settings folder, shared by other windows, other processes
/// and terminals outside the editor.
struct AgentSession {
    enum class Phase { Working, Waiting, Done };

    QString id;
    QString agent;
    QString folder;
    /// 在編輯器的哪個終端機裡執行；外面的終端機是空的 / The editor's terminal it runs in; empty for a terminal outside.
    QString terminal;
    Phase phase = Phase::Working;
    /// 它在等什麼 / What it waits for.
    QString message;
    /// 這個狀態從什麼時候開始 / When this phase began.
    QDateTime since;

    /// 由代理自己的 hook 回報，不是從終端機看出來的 / Reported by the agent's own hooks rather than guessed from its terminal.
    bool reportsItself() const;
    /// 這個代理的這一個狀態；狀態換了就不同，所以看過這一輪不會蓋掉下一輪
    /// This state of this agent. It differs once the state changes, so having seen this turn says nothing about the next.
    QString turn() const;

    bool operator==(const AgentSession&) const = default;
};

/// 終端機把自己的代號放在這個環境變數裡，代理的 hook 才知道自己在哪個分頁
/// The terminal puts its name in this variable, which is how an agent's hook knows the tab it is in.
inline constexpr char kAgentTerminalVariable[] = "JEDITOR_TERMINAL";
/// 這個行程的第 number 個終端機；名稱含有 pid，才知道編輯器還在不在
/// The terminal with this number in this process. The name holds the pid, which tells whether the editor still runs.
QString agentTerminalName(int number);

/// 處理代理 hook 送來的 JSON（Claude Code 與 Codex 的欄位相同）；不影響狀態的事件什麼都不寫。
/// Handles the JSON of an agent's hook; Claude Code and Codex use the same fields. Events that change nothing write nothing.
bool recordAgentEvent(const QString& folder, const QByteArray& json, const QString& agent, const QString& terminal);
/// 終端機自己看出來的狀態。代理有裝 hook 時以 hook 為準。
/// What the terminal itself can tell. An agent that reports through hooks takes precedence.
bool saveTerminalAgent(const QString& folder, const AgentSession& session);
/// 終端機關掉了，裡面的代理也就不在了 / The terminal is gone, and so are the agents in it.
void forgetTerminalAgents(const QString& folder, const QString& terminal);
/// 太久沒有消息的，以及終端機所屬的編輯器已經結束的會刪掉 / Those that have been silent for too long are deleted, and those whose terminal
/// belonged to an editor that has ended.
QList<AgentSession> readAgentSessions(const QString& folder);
/// 在這個專案裡工作的代理，需要處理的排前面；不含專案底下其他工作樹裡的。會讀磁碟，只能在工作執行緒呼叫。
/// The agents that work in this project, the ones that need something first, without those in other worktrees below it. Reads the
/// disk, so call it on a worker only.
QList<AgentSession> agentsInProject(const QList<AgentSession>& sessions, const QString& root);

/// 需要你的：在等你的在前，再來是做完還沒看過的，各自等最久的在前
/// Those that need you: first the ones that wait for you, then the ones that are done and unseen, the longest waiting first in each.
QList<AgentSession> agentsThatNeedYou(QList<AgentSession> sessions, const QStringList& seen);
/// 上次那個（turn()）之後的，到底了再從頭 / The one after the last one, which is given by its turn(), starting over at the end.
std::optional<AgentSession> nextAgent(const QList<AgentSession>& queue, const QString& last);
/// 看過的，新的在後；所有視窗與行程共用一份。會讀寫磁碟，只能在工作執行緒呼叫。
/// The turns that were seen, the newest last, shared by all windows and processes. These read and write the disk: workers only.
QStringList readSeenTurns(const QString& folder);
bool addSeenTurns(const QString& folder, const QStringList& turns);

/// 標題以點字轉圈開頭表示程式在忙；Claude Code、Codex 等命令列代理都這樣做
/// A title that starts with a Braille spinner means the program is busy, as Claude Code, Codex and other agents show it.
bool titleShowsWork(QStringView title);
/// 去掉開頭的轉圈或星號 / Without the spinner or star at the start.
QString titleWithoutStatus(const QString& title);

/// 從終端機的標題、通知與輸入看出代理在做什麼，給沒有裝 hook 的代理用。沒有跡象表示它是代理時，什麼都不說。
/// Tells from a terminal's title, notifications and input what an agent is doing, for agents without hooks. It says nothing while
/// there is no sign of an agent.
class TerminalAgent {
public:
    /// 以下三個在狀態改變時回傳 true / These three return true when the state changed.
    bool titleChanged(const QString& title);
    /// 響鈴沒有文字；一般殼層補全時也會響，所以要先有別的跡象 / A bell has no text. Plain shells ring it on completion as well, so it
    /// counts only after another sign.
    bool attention(const QString& text);
    /// 使用者按了 Enter / The user pressed Enter.
    bool submitted();

    std::optional<AgentSession::Phase> phase() const { return phase_; }
    QString message() const { return message_; }

private:
    bool change(std::optional<AgentSession::Phase> phase, const QString& message = {});

    std::optional<AgentSession::Phase> phase_;
    QString message_;
    bool busy_ = false;
    bool known_ = false;
};

/// 貼進代理設定檔的 hook：狀態改變時執行 helper / The hooks for an agent's settings: run the helper when its state changes.
QJsonObject claudeStatusHooks(const QString& helper);
QJsonObject codexStatusHooks(const QString& helper);

}  // namespace je
