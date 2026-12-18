#pragma once

#include "core/ClaudeChat.h"

#include <QPointer>
#include <QWidget>

#include <functional>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QTextBrowser;
class QTimer;

namespace je {

/// AI Assistant 工具視窗：透過 curl.exe 以串流呼叫 Claude（claude-opus-5-5）。憑證依序取自 ANTHROPIC_API_KEY、
/// ANTHROPIC_AUTH_TOKEN 或 ant auth login，只經子程序的環境變數傳給 curl，不寫進設定或命令列。
/// The AI Assistant tool window: streams Claude (claude-opus-5-5) through curl.exe. The credential comes from
/// ANTHROPIC_API_KEY, ANTHROPIC_AUTH_TOKEN or an ant auth login, reaches curl only through the child's
/// environment and is never written to settings or a command line.
class AssistantPanel final : public QWidget {
    Q_OBJECT

public:
    struct Context {
        QString path;
        QString text;
        QString selection;
    };
    /// command 空白時用系統的 curl.exe；測試可給替身程式 / An empty command uses the system curl.exe; tests may pass a stand-in.
    explicit AssistantPanel(std::function<Context()> context, QStringList command = {}, QWidget* parent = nullptr);
    ~AssistantPanel() override;

    void send(const QString& question);
    void newChat();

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
    QPushButton* send_;
    QPushButton* stop_;
    QLabel* status_;
    QTimer* renderTimer_;
    QPointer<QProcess> process_;
    QList<ChatTurn> history_;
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
    QString markdown_;
    bool resolving_ = false;
};

}  // namespace je
