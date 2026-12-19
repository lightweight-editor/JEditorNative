#pragma once

#include "core/ConsoleProcess.h"
#include "core/RunConfig.h"

#include <QObject>
#include <QPointer>

#include <functional>

namespace je {

/// 展開後的一步：先跑的另一個執行設定，或一行外部指令。
/// One expanded step: another configuration to run first, or an external command.
struct LaunchStep {
    enum class Kind { Configuration, Command };

    Kind kind = Kind::Command;
    /// Configuration 步驟要跑的設定 / The configuration a Configuration step runs.
    RunConfig config;
    /// Command 步驟的指令 / The command of a Command step.
    BeforeLaunchTask task;
    /// 列出這一步的設定；外部指令的輸出放在它的分頁。
    /// The configuration that lists this step; an external command's output goes to its tab.
    QString owner;
};

struct BeforeLaunchPlan {
    QList<LaunchStep> steps;
    /// 非空時不能啟動（循環、找不到設定、步驟太多）/ When set the launch cannot start (a cycle, a missing configuration, too many steps).
    QString error;
};

/// 依序展開一個設定的前置工作：另一個設定自己的前置工作排在它前面，和 PyCharm 一樣。
/// Expand a configuration's before-launch tasks in order; another configuration's own tasks come
/// before it, as in PyCharm.
BeforeLaunchPlan planBeforeLaunch(const RunConfig& config, const QList<RunConfig>& configs);

/// 第一個互相等待的循環，例如 {A, B, A}；沒有循環時為空。
/// The first cycle of configurations waiting on each other, such as {A, B, A}; empty when none.
QStringList beforeLaunchCycle(const QList<RunConfig>& configs);

/// 外部指令轉成程式與參數；不經過 shell，所以拒絕 cmd 與批次檔。失敗時回傳空指令並說明原因。
/// Turn an external command into a program and arguments. Nothing runs through a shell, so cmd and
/// batch files are refused. On failure the command is empty and error says why.
RunCommand externalCommand(const BeforeLaunchTask& task, const QString& projectRoot, const QProcessEnvironment& base,
                           QString* error = nullptr);

/// 清單裡顯示的一行說明 / The one-line description shown in a list.
QString describeBeforeLaunchTask(const BeforeLaunchTask& task);

/// 一步一步非同步執行前置工作；任何一步以非零結束、無法啟動或被停止，整串就失敗。
/// Runs the before-launch steps one after another, asynchronously. A step that exits non-zero,
/// cannot start or is stopped fails the whole chain.
class BeforeLaunchChain final : public QObject {
    Q_OBJECT

public:
    /// 準備一個設定的指令；失敗時以空指令回呼（必須回呼一次）。
    /// Prepares a configuration's command; calls back once, with an empty command on failure.
    using Prepare = std::function<void(const RunConfig&, std::function<void(RunCommand)>)>;
    /// 啟動一步並回傳它的程序（例如放進 Run 分頁）；未設定時在背景啟動。
    /// Starts one step and returns its process (in a Run tab, say); without it the step runs unseen.
    using Launch = std::function<ConsoleProcess*(const LaunchStep&, const RunCommand&)>;

    BeforeLaunchChain(QList<LaunchStep> steps, QString projectRoot, QObject* parent = nullptr);

    void setPrepare(Prepare prepare) { prepare_ = std::move(prepare); }
    void setLaunch(Launch launch) { launch_ = std::move(launch); }
    void start();
    /// 停掉正在跑的一步，整串以失敗結束 / Stop the running step; the chain ends as failed.
    void cancel();
    bool isActive() const { return started_ && !done_; }

signals:
    void finished(bool succeeded, const QString& message);

private:
    void next();
    void launchStep(const RunCommand& command);
    void onProcessFinished(int exitCode, bool crashed, const QString& launchError);
    void release();
    void finish(bool succeeded, const QString& message);
    QString stepTitle() const;

    QList<LaunchStep> steps_;
    QString projectRoot_;
    Prepare prepare_;
    Launch launch_;
    qsizetype index_ = -1;
    QPointer<ConsoleProcess> process_;
    bool started_ = false;
    bool done_ = false;
};

}  // namespace je
