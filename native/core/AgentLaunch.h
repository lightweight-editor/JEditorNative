#pragma once

#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

namespace je {

/// 可以在編輯器裡啟動的命令列代理 / A command-line agent that the editor can start.
struct AgentProgram {
    QString name;
    /// 在終端機裡輸入的指令，使用者可以加上參數 / The command as typed in a terminal, to which the user may add options.
    QString command;
};
const QList<AgentProgram>& knownAgents();

/// 啟動一個代理要的東西 / What it takes to start an agent.
struct AgentRequest {
    /// 空的表示只跑準備指令 / Empty to run the setup only.
    QString command;
    QString prompt;
    /// 先執行的指令，一行一個；有一個失敗就停下來 / Commands to run first, one per line. The first failure stops everything.
    QStringList setup;
    /// 在哪裡執行；空的是專案的資料夾 / Where it runs, or empty for the project's folder.
    QString folder;
    /// 分頁上的名稱；空的由指令看出來 / The name on the tab, or empty to tell it by the command.
    QString name;

    bool isEmpty() const { return command.isEmpty() && setup.isEmpty(); }
};

/// Windows 的命令列最長 32767 個字元，跳脫後可能變成兩倍
/// A Windows command line holds 32767 characters, and escaping can double the length.
inline constexpr qsizetype kMaxAgentPrompt = 12000;

/// 代理的名稱；不認得的就是程式的檔名 / The agent's name, or the program's file name for an unknown one.
QString agentName(const QString& command);
/// 使用者的參數加上要做的事與狀態 hook。只加代理接受的參數，權限完全照使用者自己的設定。
/// The user's options followed by the prompt and the status hooks. The agent's permissions stay as the user set them up.
QStringList agentArguments(const QString& command, const QString& prompt, const QString& claudeHooksFile);
/// npm 在 Windows 只裝批次檔；從內容找出它執行的 JavaScript（相對於批次檔的路徑）。看不懂時是空的。
/// On Windows npm installs only a batch file. This finds the JavaScript that it runs, relative to the batch file, or nothing.
QString npmEntryPoint(const QString& batch);
/// 可以直接啟動的程式與它前面的參數。project 裡的程式不算，免得別人的專案換掉代理。會讀磁碟，只能在工作執行緒呼叫。
/// The program to start and what precedes the arguments. Programs inside project do not count, so that somebody else's project cannot
/// replace the agent. Reads the disk, so call it on a worker only.
QStringList findAgentProgram(const QString& program, const QProcessEnvironment& environment, const QString& project);
/// 寫好給 Claude Code 的 hook 檔案，回傳路徑；失敗時是空的 / Writes the hooks for Claude Code and returns the file, or nothing on failure.
QString writeClaudeHooks(const QString& folder, const QString& helper);

}  // namespace je
