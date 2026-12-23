#pragma once

#include "core/ConsoleProcess.h"

#include <functional>

#include <QString>
#include <QWidget>

class QLineEdit;
class QTabWidget;
class QToolButton;
class QLabel;
class QTreeWidget;

namespace je {

class ConsoleOutput;
struct RunOptions {
    QString title;
    std::function<void()> rerun;
    ConsoleDirectory directory;
    QString displayCommand;
    std::function<void(const QString&, int, int)> openLocation;
    /// 保留分頁原有的輸出（前置工作的輸出留在主程式上方）/ Keep the tab's output (before-launch output stays above the program's).
    bool keepOutput = false;
    /// 輸出裡要遮掉的值，例如經由環境變數帶進去的密碼 / Values masked in the output, such as a password handed over in a variable.
    QStringList hidden;
};

/// 一次執行的主控台：輸出（ANSI 顏色、\r 進度列）、標準輸入、重新執行與停止。
/// One run's console: output (ANSI colours, \r progress bars), standard input, rerun and stop.
class RunConsole : public QWidget {
    Q_OBJECT

public:
    explicit RunConsole(QWidget* parent = nullptr);

    ConsoleProcess* run(const RunCommand& command, RunOptions options = {});
    void stop();
    bool isRunning() const;
    void clear();
    /// 用上次的指令再跑一次（Ctrl+F5）/ Run the last command again (Ctrl+F5).
    void rerun();

signals:
    void locationActivated(const QString& path, int line, int column);
    void runningChanged(bool running);
    /// 程式結束：結束代碼與是否被停掉（系統通知用）/ The program ended: its exit code and whether it was
    /// stopped (for system notifications).
    void ended(int exitCode, bool crashed);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void onFinished(int exitCode, bool crashed, const QString& launchError);
    void sendInput();
    bool jumpToLocation(const QString& line);

    ConsoleOutput* output_;
    QLineEdit* input_;
    QToolButton* rerunButton_;
    QToolButton* stopButton_;
    ConsoleProcess* process_ = nullptr;
    RunCommand command_;
    std::function<void()> rerun_;
    std::function<void(const QString&, int, int)> openLocation_;
};

/// 執行面板：每個執行設定一個分頁，像 PyCharm 的 Run 工具視窗；同一設定再執行會先停掉上一次。
/// The Run panel: one tab per run configuration, like PyCharm's Run tool window; running the same
/// configuration again stops the previous run first.
class RunPanel : public QWidget {
    Q_OBJECT

public:
    explicit RunPanel(QWidget* parent = nullptr);

    ConsoleProcess* run(const QString& title, const RunCommand& command, RunOptions options = {});
    /// 重新執行目前分頁；沒有分頁時回傳 false / Rerun the current tab; false when there is none.
    bool rerunCurrent();
    /// 正在跑的分頁標題，以及停掉其中一個 / The titles of the running tabs, and stopping one of them.
    QStringList runningTitles() const;
    void stopTitled(const QString& title);
    /// 停掉目前分頁的程式 / Stop the program of the current tab.
    void stop();
    bool isRunning() const;

signals:
    void locationActivated(const QString& path, int line, int column);
    void runningChanged(bool anyRunning);
    /// 某個分頁的程式結束了（覆蓋率等後續處理用）/ A tab's program ended (for follow-ups such as coverage).
    void runFinished(const QString& title);
    /// 同上，附結束代碼（系統通知用）/ The same, with the exit code (for system notifications).
    void runEnded(const QString& title, int exitCode, bool crashed);

private:
    RunConsole* consoleFor(const QString& title);
    void closeConsole(int index);

    QTabWidget* tabs_;
};

class TestsPanel;

/// 執行設定及正在執行的工作 / Saved configurations and active jobs.
class ServicesPanel : public QWidget {
    Q_OBJECT

public:
    ServicesPanel(RunPanel* run, TestsPanel* tests, QWidget* parent);
    void setConfigs(const QList<RunConfig>& configs);
    /// Docker 分頁找 docker 時要略過的專案資料夾 / The project folder the Docker page skips when finding docker.
    void setProject(const QString& project) { project_ = project; }

signals:
    void runRequested(const RunConfig& config);
    void editRequested();
    void message(const QString& text);

private:
    void refresh();
    void showDocker(QWidget* page);
    RunPanel* run_;
    TestsPanel* tests_;
    QTreeWidget* list_;
    QList<RunConfig> configs_;
    QString project_;
};

}  // namespace je
