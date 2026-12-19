#pragma once

#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

namespace je {

class AnsiParser;

/// AI 助理可用的後端：Claude API（curl 串流）或本機已登入的 AI 命令列工具。命令列工具各自用自己的帳號與
/// 權限設定，在專案資料夾執行，編輯器只把問題交給它並顯示輸出。
/// The AI Assistant's backends: the Claude API (streamed through curl) or an AI command-line tool the user has
/// already signed in to. A command-line tool uses its own account and permission settings and runs in the
/// project folder; the editor only hands it the question and shows its output.
struct AssistantBackend {
    QString id;
    QString label;
    /// 預設命令列；空白表示 Claude API。含 {prompt} 時問題放進該參數，否則從標準輸入送入。
    /// The default command line; empty means the Claude API. With {prompt} the question replaces that argument,
    /// otherwise it goes in on standard input.
    QString command;
};

inline constexpr char kAssistantApiBackend[] = "api";
inline constexpr char kAssistantCustomBackend[] = "custom";
inline constexpr char kAssistantPromptPlaceholder[] = "{prompt}";
/// Windows 命令列上限 32767 字元，留空間給程式路徑與其他參數
/// Windows command lines stop at 32,767 characters; leave room for the program path and other arguments.
inline constexpr qsizetype kMaxArgumentPrompt = 30000;

/// 內建後端，順序就是選單順序 / The built-in backends, in menu order.
const QList<AssistantBackend>& assistantBackends();
/// 找不到時回傳 Claude API / Unknown ids fall back to the Claude API.
AssistantBackend assistantBackend(const QString& id);

/// 設定裡存的後端與每個後端的命令列 / The backend and per-backend command lines kept in settings.
QString savedAssistantBackend();
void saveAssistantBackend(const QString& id);
/// 使用者改過就用改過的，否則用預設 / The user's command line when edited, otherwise the default.
QString assistantCommand(const QString& id);
void saveAssistantCommand(const QString& id, const QString& command);

struct AssistantInvocation {
    QString program;
    QStringList arguments;
    /// 為真時問題寫進標準輸入 / When true the question is written to standard input.
    bool promptOnStdin = true;
    QString problem;
};

/// 在 PATH 的絕對路徑裡找程式（.exe，再來 .cmd／.bat），不接受專案裡的同名檔案。
/// Finds a program on the absolute PATH entries (.exe, then .cmd/.bat), never one inside the project.
QString findAssistantProgram(const QString& name, const QProcessEnvironment& environment, const QString& project);
/// 批次檔經由 cmd.exe 執行，參數裡不能有 cmd 會解讀的字元 / A batch file runs through cmd.exe, so no argument may
/// contain a character cmd interprets.
bool batchSafeArgument(const QString& argument);
/// 由命令列與問題組出要啟動的程式 / Builds the program to start from a command line and the question.
AssistantInvocation assistantInvocation(const QString& command, const QString& prompt, const QProcessEnvironment& environment,
                                        const QString& project);

/// 命令列工具沒有對話記憶：把先前的問答接在新問題前面。
/// Command-line tools keep no conversation, so earlier questions and answers go before the new one.
struct CliExchange {
    QString question;
    QString answer;
};
QString cliConversationPrompt(const QList<CliExchange>& earlier, const QString& question);
/// 去掉 ANSI 跳脫序列與 \r，留下可顯示的文字；序列可跨兩次讀取 / Drops ANSI escape sequences and \r, leaving
/// displayable text; a sequence may span two reads.
QString cliPlainText(AnsiParser& parser, const QString& output);

}  // namespace je
