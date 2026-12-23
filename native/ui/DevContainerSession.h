#pragma once

#include "core/DevContainer.h"
#include "core/RunConfig.h"

#include <QObject>

#include <functional>
#include <optional>

class QWidget;

namespace je {

class RunPanel;

/// 把開啟的專案接到它的 Dev Container：找設定、確認、建立或啟動容器、跑設定裡的指令，然後交出一個 RemoteHost，執行、
/// 測試、偵錯與語言伺服器都經由它進容器。建置與指令的輸出顯示在執行視窗。
/// Connects the open project to its Dev Container: finds the configuration, asks, creates or starts the container, runs the
/// configured commands, and hands out a RemoteHost through which runs, tests, debugging and the language server enter it.
/// Output of the build and the commands goes to the Run window.
class DevContainerSession final : public QObject {
    Q_OBJECT

public:
    DevContainerSession(RunPanel* run, QWidget* window);

    /// 開啟；rebuild 時丟掉舊容器重新建立 / Open; rebuild discards the old container and creates a new one.
    void open(const QString& project, bool rebuild);
    /// 回到這台電腦，並依設定停止容器 / Return to this computer and stop the container, as its configuration says.
    void close();
    const std::optional<RemoteHost>& host() const { return host_; }
    bool isOpening() const { return opening_; }
    QString name() const { return config_.name; }
    bool hasLanguageServer() const { return languageServer_; }
    void setHasLanguageServer(bool found) { languageServer_ = found; }
    /// 從這台電腦連得到容器的這個埠 / Whether this port of the container can be reached from this computer.
    bool publishes(int port) const { return state_.ports.contains(port); }
    /// 進入容器的互動式終端機指令；沒有開啟的容器時為空 / An interactive terminal command into the container; empty without one.
    QStringList terminalCommand(QProcessEnvironment& environment) const;

signals:
    /// 進入或離開了容器 / The container was entered or left.
    void changed();
    void message(const QString& text);

private:
    struct Found;
    using Next = std::function<void()>;
    using Output = std::function<void(bool ok, const QByteArray& output)>;

    void locate(const QString& project, bool rebuild);
    void choose(const Found& found, bool rebuild);
    void load(const QString& project, const QString& file, bool rebuild);
    void lookUp(bool rebuild);
    void decide(bool rebuild);
    void confirmCreate(bool replaces);
    void confirmChanged();
    void create();
    void createSteps();
    void start();
    void entered(bool wasRunning);
    void verifyFolder(Next next);
    void runCommands(bool wasRunning, bool ready);
    void probe();
    void fail(const QString& text);

    RunCommand engineCommand(const QStringList& arguments) const;
    RunCommand insideCommand(const QStringList& command) const;
    RunCommand composeCommand(bool build);
    RunCommand cliCommand() const;
    /// 依序執行並把輸出顯示在執行視窗，任何一個失敗就停 / Run in order with output in the Run window; stop at a failure.
    void runSteps(QList<RunCommand> steps, Next done);
    /// 讀回輸出的短指令 / A short command whose output is read.
    void ask(const QStringList& arguments, bool jsonOnly, Output done);
    /// 讀回容器狀態後繼續；沒有容器時 state_.id 為空 / Continue once the container's state is read; without one state_.id is empty.
    void inspect(Next next);

    RunPanel* run_;
    QWidget* window_;
    DevContainerConfig config_;
    DevContainerState state_;
    QStringList containers_;
    QString engine_;
    QStringList cli_;
    std::optional<RemoteHost> host_;
    bool opening_ = false;
    bool shown_ = false;
    bool languageServer_ = false;
    /// 每次開啟或離開都加一，舊的回覆就此作廢 / Counts every opening and leaving; answers to an earlier one are dropped.
    int generation_ = 0;
};

}  // namespace je
