#pragma once

#include "core/AgentSessions.h"

#include <QHash>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <optional>

class QMenu;
class QStackedWidget;
class QTabWidget;

namespace je {

class TerminalWidget;

/// 這台電腦上找到的殼層 / A shell found on this machine.
struct ShellChoice {
    QString name;
    QStringList command;
};

/// 找常見的殼層（Windows：pwsh、powershell、cmd、Git Bash、wsl），只用 PATH 的絕對目錄與 Git 的安裝資料夾，
/// 略過專案裡的同名程式。會讀磁碟，只能在工作執行緒呼叫。
/// Finds the common shells (on Windows: pwsh, powershell, cmd, Git Bash, wsl) in absolute PATH directories
/// and Git's install folder, skipping same-named programs inside the project. It touches the disk, so call
/// it on a worker thread only.
QList<ShellChoice> detectShells(const QProcessEnvironment& environment, const QString& project);
/// Git for Windows 的 bash.exe 可能在的位置：由 git.exe 的位置與標準安裝資料夾推出，不碰磁碟。
/// Where Git for Windows' bash.exe may be, derived from git.exe's location and the standard install
/// folders without touching the disk.
QStringList gitBashCandidates(const QString& gitProgram, const QProcessEnvironment& environment);
/// 組成 QProcess::splitCommand 讀得回同一串參數的一行文字（含空白或引號的參數加上引號）。
/// One line that QProcess::splitCommand reads back into the same arguments; arguments with spaces or
/// quotes are quoted.
QString shellCommandLine(const QStringList& command);

/// 終端機工具面板：多個分頁，每個分頁一個殼層或指令（例如 Python 主控台）。
/// The Terminal tool panel: tabs, each running a shell or a command such as the Python console.
///
/// 第一次顯示時才啟動殼層，沒打開過終端機就不多花任何記憶體。
/// The first shell starts only when the panel is first shown, so a terminal that is never opened
/// costs no memory.
class TerminalPanel : public QWidget {
    Q_OBJECT

public:
    explicit TerminalPanel(QWidget* parent = nullptr);
    ~TerminalPanel() override;

    /// 未指定時在啟動工作執行緒上尋找殼層，避免介面等待遠端 PATH 項目。
    /// When unset, discover the shell on the launch thread. Remote PATH entries can take time.
    void setDefaultShell(const QStringList& command);
    /// 新殼層分頁用的資料夾與環境（換專案時更新）/ Folder and environment for new shell tabs (updated per project).
    void setContext(const QString& workingDirectory, const QProcessEnvironment& environment);

    void openShell(const QString& workingDirectory, const QProcessEnvironment& environment);
    TerminalWidget* openCommand(const QStringList& command, const QString& workingDirectory, const QProcessEnvironment& environment,
                     const QString& title);
    /// 把含有終端機的整頁（例如 Python Console 與它的變數窗格）加成指令分頁；terminal 必須在 page 裡。
    /// Add a whole page holding a terminal (the Python Console with its variables pane, say) as a command
    /// tab; terminal must live inside page.
    void addCommandPage(QWidget* page, TerminalWidget* terminal, const QString& title);
    /// 在目前的資料夾開一個新殼層 / Open a new shell in the current context.
    void newTerminal();
    /// 只為這個分頁用指定的殼層，不改預設 / Use this shell for one new tab without changing the default.
    void newTerminalWith(const ShellChoice& shell);
    /// 把這個終端機的分頁帶到前面 / Bring this terminal's tab to the front.
    void showTerminal(TerminalWidget* terminal);
    /// 把焦點放到目前的終端機，沒有就開一個 / Focus the current terminal, opening one if there is none.
    void focusTerminal();
    TerminalWidget* currentTerminal() const;
    const QProcessEnvironment& environment() const { return environment_; }
    TerminalWidget* terminalNamed(const QString& name) const;
    /// 關掉分頁，裡面的程式也會結束 / Closes the tab, which ends the program in it.
    void closeTerminalNamed(const QString& name);
    /// 還在執行的終端機的代號 / The names of the terminals that still run.
    QStringList openTerminals() const;
    /// 每個終端機裡的程式編號與終端機的名稱 / The number of the program in each terminal, and the terminal's name.
    QHash<qint64, QString> processes() const;
    /// 在分頁上標出代理的狀態 / Mark the agents' state on the tabs.
    void showAgents(const QList<AgentSession>& agents);

signals:
    void locationActivated(const QString& path, int line, int column);
    /// 從終端機看出代理的狀態變了 / The terminal shows that its agent's state changed.
    void agentChanged(const je::AgentSession& agent);
    /// 終端機裡已經沒有代理 / The terminal has no agent any more.
    void agentGone(const QString& terminal);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void addTerminal(QWidget* page, TerminalWidget* terminal, const QString& title, bool closeOnExit);
    /// 分頁裡的終端機：分頁本身，或分頁裡的那一個 / A tab's terminal: the tab itself or the one inside it.
    static TerminalWidget* terminalIn(QWidget* page);
    int pageIndex(const TerminalWidget* terminal) const;
    void followAgent(TerminalWidget* terminal);
    void reportAgent(TerminalWidget* terminal);
    void closeTerminal(int index);
    void updateEmptyState();
    QString nextShellTitle(const QString& base) const;
    void populateShellMenu();
    void detectShellsLater();

    QStackedWidget* stack_;
    QTabWidget* tabs_;
    QWidget* empty_;
    std::optional<QStringList> shell_;
    QMenu* shellMenu_;
    /// 偵測過的殼層；換專案時清掉重找 / The detected shells; cleared and found again for another project.
    std::optional<QList<ShellChoice>> shells_;
    bool detecting_ = false;
    QString workingDirectory_;
    QProcessEnvironment environment_;
    bool shownOnce_ = false;
    QHash<TerminalWidget*, TerminalAgent> agents_;
};

}  // namespace je
