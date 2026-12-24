#pragma once

#include "core/BackgroundTasks.h"
#include "core/HttpRequests.h"

#include <QByteArray>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QComboBox;
class QFrame;
class QImage;
class QLabel;
class QProcess;
class QWidget;

namespace je {

class CodeEditor;
class HttpClientPanel;

/// PyCharm 的 HTTP Client：.http／.rest 檔的請求行旁有執行標記，Ctrl+Enter 執行游標所在的請求，Alt+Enter 列出
/// 「Run」；編輯器上方的橫幅選環境（http-client.env.json 與 http-client.private.env.json）並可執行檔案裡的全部請求。
/// 請求由系統的 curl 以參數清單送出（本文經標準輸入，不上命令列），回應顯示在 HTTP Client 工具視窗並存進每個專案
/// 最近 50 筆的紀錄（在編輯器自己的設定資料夾裡，不在專案中）。解析、讀檔與寫紀錄都在工作執行緒。
/// PyCharm's HTTP Client: request lines of .http / .rest files get run markers, Ctrl+Enter runs the request at the
/// caret and Alt+Enter offers Run; a banner above the editor picks the environment (http-client.env.json and
/// http-client.private.env.json) and runs every request in the file. Requests go out through the system curl from an
/// argument list (the body through standard input, never on the command line); responses appear in the HTTP Client
/// tool window and join the project's last 50 in a history kept in the editor's own settings folder, not the project.
/// Parsing, file reads and history writes run on worker threads.
///
/// 請求排隊等著，輪到時才代換變數，所以前一個回應的處理腳本設定的變數（見 core/HttpHandlers）後面的請求用得到。這些變數
/// 蓋過同名的環境變數，只留在記憶體裡，換專案就清掉。
/// Queued requests get their variables only when their turn comes, so what the handler of an earlier response set (see
/// core/HttpHandlers) is there for the later ones. These variables override environment variables of the same name, stay
/// in memory only and are cleared when the project changes.
class HttpClient : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<QString()> projectRoot;
        std::function<CodeEditor*()> currentEditor;
        /// 建立（第一次）並顯示工具視窗 / Create the tool window on first use and show it.
        std::function<HttpClientPanel*()> showPanel;
        std::function<void(const QString&)> openFile;
        std::function<void(const QString&)> status;
    };

    HttpClient(Hooks hooks, QWidget* bannerParent, QObject* parent = nullptr);
    ~HttpClient() override;

    /// 放在編輯器上方的橫幅，由視窗放進版面 / The banner above the editors; the window puts it in its layout.
    QWidget* banner() const;
    /// 目前的分頁換了 / The current tab changed.
    void editorChanged();
    /// 執行某一行所在的請求 / Run the request that holds a line.
    void runAt(CodeEditor* editor, int line);
    void runAll(CodeEditor* editor);
    void showHistory();
    void cancel();
    /// 測試可換成替身程式；空白時找系統的 curl / Tests may use a stand-in; empty finds the system curl.
    void setCurlProgram(const QString& program);
    QString historyDirectory() const;
    QString environment() const { return environment_; }
    void setEnvironment(const QString& name);
    bool isRunning() const;
    /// 回應處理腳本設定的變數 / The variables set by response handlers.
    const QHash<QString, QString>& handlerVariables() const { return handlerVariables_; }

signals:
    /// 一個請求結束並顯示後發出（測試用）/ Emitted once a request has finished and been shown (for tests).
    void exchangeFinished();
    /// 環境清單讀好後發出（測試用）/ Emitted once the environment list has loaded (for tests).
    void environmentsLoaded();

private:
    /// 排隊中的請求，還沒代換變數 / A queued request whose variables are not substituted yet.
    struct Queued {
        HttpRequestBlock block;
        QHash<QString, QString> variables;
        QString filePath;
        QString projectRoot;
    };

    struct Running {
        PreparedHttpRequest request;
        QStringList arguments;
        QByteArray output;
        QByteArray errors;
        QDateTime time;
        QElapsedTimer elapsed;
        bool truncated = false;
        QString projectRoot;
    };

    void createBanner(QWidget* parent);
    void styleBanner();
    void loadEnvironments(const QString& filePath);
    void environmentChosen(int index);
    void startRun(CodeEditor* editor, const QList<int>& indexes);
    void startNext();
    void send(PreparedHttpRequest request, const QString& projectRoot);
    void startProcess(const PreparedHttpRequest& request);
    void readOutput();
    void processFinished(int exitCode, bool crashed);
    void completeExchange(int exitCode, bool crashed);
    void showExchange(const HttpHistoryEntry& entry, const QString& text, const QImage& image);
    HttpClientPanel* panel();
    void loadHistory();
    void loadEntry(const HttpHistoryEntry& entry);
    void finishTask();

    Hooks hooks_;
    QFrame* banner_ = nullptr;
    QComboBox* environments_ = nullptr;
    QLabel* environmentNote_ = nullptr;
    QPointer<CodeEditor> editor_;
    QMetaObject::Connection languageConnection_;
    QString environment_;
    QString curl_;
    bool curlResolved_ = false;
    QList<Queued> queue_;
    QHash<QString, QString> handlerVariables_;
    /// handlerVariables_ 屬於這個專案 / The project handlerVariables_ belong to.
    QString handlerProject_;
    bool preparing_ = false;
    QPointer<QProcess> process_;
    Running running_;
    bool completing_ = false;
    int runGeneration_ = 0;
    int environmentGeneration_ = 0;
    int historyGeneration_ = 0;
    bool historyLoaded_ = false;
    BackgroundTasks::Id task_ = 0;
    QPointer<HttpClientPanel> panel_;
};

}  // namespace je
