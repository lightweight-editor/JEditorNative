#pragma once

#include "core/AnsiText.h"
#include "core/AssistantBackends.h"
#include "core/ClaudeChat.h"
#include "core/OpenAiChat.h"

#include <QPointer>
#include <QStringDecoder>
#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QTextBrowser;
class QTimer;
class QToolButton;

namespace je {

/// AI Assistant 工具視窗。預設透過 curl.exe 以串流呼叫 Claude：憑證依序取自 ANTHROPIC_API_KEY、
/// ANTHROPIC_AUTH_TOKEN 或 ant auth login，只經子程序的環境變數傳給 curl，不寫進設定或命令列。也可以改用本機的
/// AI 命令列工具（claude -p、codex exec、gemini -p、agy -p 或自訂指令），在專案資料夾執行。
/// The AI Assistant tool window. By default it streams Claude through curl.exe: the credential
/// comes from ANTHROPIC_API_KEY, ANTHROPIC_AUTH_TOKEN or an ant auth login, reaches curl only through the child's
/// environment and is never written to settings or a command line. A local AI command-line tool (claude -p, codex
/// exec, gemini -p, agy -p or a custom command) can be chosen instead; it runs in the project folder.
class AssistantPanel final : public QWidget {
    Q_OBJECT

public:
    struct Context {
        QString path;
        QString text;
        QString selection;
        /// 命令列工具的工作目錄 / The working directory for command-line tools.
        QString root;
    };
    /// command 空白時用系統的 curl.exe；測試可給替身程式。只用於 Claude API 後端。
    /// An empty command uses the system curl.exe; tests may pass a stand-in. Used only by the Claude API backend.
    explicit AssistantPanel(std::function<Context()> context, QStringList command = {}, QWidget* parent = nullptr);
    ~AssistantPanel() override;

    void send(const QString& question);
    void newChat();
    /// 切換後端；對話記憶重新開始，因為各後端的歷史格式不同 / Switches the backend; the conversation memory starts
    /// over because each backend keeps its history differently.
    void setBackend(const QString& id);
    QString backend() const { return backendId_; }

    /// 代理模式的工具執行者：讀取直接回答，編輯先問使用者。done(文字, 是否錯誤) 可以晚點才呼叫。
    /// The agent mode's tool runner: reading answers at once, editing asks the user first. done(text, isError) may be
    /// called later.
    using ToolRunner = std::function<void(const QString& name, const QJsonObject& input, std::function<void(const QString&, bool)> done)>;
    /// 設定後才顯示「代理模式」選項 / The Agent mode option appears only once this is set.
    void setToolRunner(ToolRunner runner);

    struct Credential {
        QString value;
        bool bearer = false;
        QString problem;
    };
    /// 只在工作執行緒呼叫 / Worker only.
    static Credential findCredential();

signals:
    void message(const QString& text);

private:
    void start();
    void startCli(const QString& question, const QString& prompt);
    void startOpenAi(const QString& question, const QString& prompt);
    void readOpenAi();
    void finishedOpenAi();
    void editEndpoint();
    void chooseModel();
    void setModel(const QString& id);
    void showModel();
    bool usesOpenAi() const;
    void readCli();
    void finishedCli();
    void editCommand();
    QString speaker() const;
    void runTools();
    void runNextTool();
    void abandon(const QString& note);
    void readStream();
    void finished();
    void render();
    void stop();
    void updateButtons();

    std::function<Context()> context_;
    QStringList command_;
    QTextBrowser* transcript_;
    QPlainTextEdit* input_;
    QCheckBox* includeFile_;
    QCheckBox* agentMode_;
    QComboBox* backends_;
    QToolButton* commandButton_;
    QPushButton* send_;
    QPushButton* stop_;
    QLabel* status_;
    QTimer* renderTimer_;
    QPointer<QProcess> process_;
    QList<ChatTurn> history_;
    /// 每次提問時定下來，問答途中改選項才不會動到已送出的前綴
    /// Fixed when a question is sent, so changing an option midway leaves the prefix already sent alone.
    QString model_;
    bool agent_ = false;
    ToolRunner tools_;
    Credential credential_;
    /// 這次提問開始前的歷史長度；失敗或停止時退回這裡，不留下沒有結果的工具呼叫
    /// The history length before this question; failure or Stop truncates back to it, so no tool call is left unanswered.
    qsizetype questionStart_ = 0;
    int rounds_ = 0;
    QList<QJsonObject> pendingCalls_;
    QJsonArray pendingResults_;
    quint64 generation_ = 0;
    bool runningTools_ = false;
    ClaudeStream stream_;
    OpenAiStream openAi_;
    QString markdown_;
    bool resolving_ = false;
    QString backendId_;
    /// 命令列工具的對話：問題（不含檔案內容）與回答 / The command-line conversation: questions (without file
    /// contents) and answers.
    QList<CliExchange> cliHistory_;
    QString cliQuestion_;
    QString cliAnswer_;
    QString cliErrors_;
    AnsiParser cliAnsi_;
    QStringDecoder cliDecoder_{QStringDecoder::Utf8};
};

}  // namespace je
