#pragma once

#include "core/GitWorker.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

class QProcess;
class QTimer;

namespace je {

/// 一個專案的 Git 倉庫：在背景以 git 命令列查狀態與執行命令，不卡介面執行緒。
/// The Git repository of a project: queries status and runs commands with the git command line in
/// the background, never blocking the UI thread.
///
/// Commands run one at a time per lane: reads (status, file contents, branches) and writes (commit,
/// push, checkout) have separate lanes, so a slow push does not hold back the status.
class GitRepository : public QObject {
    Q_OBJECT

public:
    /// 命令結果；output 是標準輸出，errorText 是標準錯誤 / A command's result: stdout and stderr.
    using Handler = std::function<void(bool ok, const QByteArray& output, const QString& errorText)>;

    enum class Lane { Read, Write };

    struct Checkpoint {
        int generation;
        QString head;
        QString branch;
        GitOperation operation;
        bool operator==(const Checkpoint&) const = default;
    };
    Checkpoint checkpoint() const { return {generation_, status_.headOid, status_.branch, operation_}; }
    using SaveAll = std::function<bool(std::function<void()>)>;

    /// 非同步存檔後重新核對專案、分支和 HEAD，再繼續原來的操作。
    /// After an asynchronous save revalidate the project, branch and HEAD before resuming.
    bool prepareWrite(QObject* context, const SaveAll& saveAll, std::function<void()> retry);

    /// 多步驟工作占用同一條命令佇列，完成前不插入其他寫入。
    /// A multi-step job occupies its lane until completion, preventing interleaved writes.
    void runTask(Lane lane, QObject* context, std::function<void(const GitContext&)> task,
                 std::function<void()> finished);

    static constexpr int kRefreshDelayMs = 300;
    /// 別的程式改了檔案時，讀完狀態至少休息它所花時間的這麼多倍；大倉庫讀一次要好幾秒 / After reading the status because other programs changed
    /// files, rest for this many times as long as that took. In a large repository one reading takes seconds.
    static constexpr int kRestFactor = 20;
    static constexpr int kLongestRestMs = 60 * 1000;

    explicit GitRepository(QObject* parent = nullptr);
    ~GitRepository() override;

    /// 換專案：找出它所在的倉庫（找不到時 isValid() 為假）/ Switch project and find its repository.
    void setProjectRoot(const QString& root);
    bool hasStatus() const { return hasStatus_; }
    bool isValid() const { return !root_.isEmpty(); }
    QString root() const { return root_; }
    QString gitDir() const { return gitDir_; }
    const GitStatus& status() const { return status_; }
    GitOperation operation() const { return operation_; }

    /// 倉庫內的相對路徑（/ 分隔）；不在倉庫裡時回傳空字串。
    /// The '/'-separated path inside the repository, or an empty string for a path outside it.
    QString relativePath(const QString& absolutePath) const;
    QString absolutePath(const QString& relativePath) const;

    /// 稍後重新讀取狀態；短時間內多次呼叫只會跑一次。
    /// Re-read the status shortly; several calls in quick succession run it once.
    void scheduleRefresh();
    /// 別的程式改了檔案：不急，而且不能一直讀 / Other programs changed files: no hurry, and never one reading after the other.
    void scheduleQuietRefresh();

    /// 在倉庫根目錄執行 git；context 消失後不呼叫 handler。stdinData 非空時寫入標準輸入。
    /// Run git in the repository root; handler is not called once context is gone. stdinData, when
    /// not empty, is written to standard input.
    void run(const QStringList& arguments, Lane lane, QObject* context, Handler handler,
             const QByteArray& stdinData = {});

    /// 執行會改變倉庫的命令，完成後記錄輸出、發出 commandFinished 並重新讀取狀態。
    /// Run a command that changes the repository; afterwards its output is logged, commandFinished
    /// is emitted and the status is re-read.
    void runCommand(const QString& title, const QStringList& arguments, const QByteArray& stdinData = {},
                    std::function<void(bool ok)> then = {});

    /// HEAD 版本的檔案內容（換行為 \n）；檔案不在 HEAD 裡時 ok 為假。
    /// The file's content at HEAD, with \n line endings; ok is false when HEAD does not have it.
    void fetchHeadText(const QString& absolutePath, QObject* context,
                       std::function<void(bool ok, const QString& text)> handler);

signals:
    void rootChanged();
    void statusChanged();
    /// HEAD 指到別的提交（提交、切換分支、拉取之後）/ HEAD moved: after a commit, checkout or pull.
    void headChanged();
    void commandFinished(bool ok, const QString& title, const QString& output);
    void log(const QString& text);

private:
    struct Job {
        QStringList arguments;
        QByteArray stdinData;
        QString workingDirectory;
        QPointer<QObject> context;
        bool hasContext = false;
        Handler handler;
        int generation = 0;
        std::function<void(const GitContext&)> task;
        std::function<void()> finished;
    };

    void enqueue(Job job, Lane lane);
    void startNext(Lane lane);
    void startTask(Lane lane, const std::shared_ptr<Job>& job);
    void finishJob(Lane lane, QProcess* process, const Job& job, bool ok);
    void refreshNow();
    void applyStatus(const GitSnapshot& snapshot);

    QString root_;
    QString gitDir_;
    GitStatus status_;
    bool hasStatus_ = false;
    GitOperation operation_ = GitOperation::None;
    QList<Job> queues_[2];
    QProcess* running_[2] = {nullptr, nullptr};
    bool busy_[2] = {false, false};
    std::shared_ptr<std::atomic_bool> cancelled_ = std::make_shared<std::atomic_bool>(false);
    QTimer* refreshTimer_;
    QElapsedTimer sinceStatus_;
    qint64 statusMs_ = 0;
    int generation_ = 0;
};

}  // namespace je
