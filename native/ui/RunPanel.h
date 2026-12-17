#pragma once

#include "core/AnsiText.h"
#include "core/RunConfig.h"

#include <QProcess>
#include <QString>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QStringDecoder>
#include <QWidget>

class QLineEdit;
class QPlainTextEdit;
class QTabWidget;
class QToolButton;
class QLabel;
class QTreeWidget;

namespace je {

/// 一次執行的主控台：輸出（ANSI 顏色、\r 進度列）、標準輸入、重新執行與停止。
/// One run's console: output (ANSI colours, \r progress bars), standard input, rerun and stop.
class RunConsole : public QWidget {
    Q_OBJECT

public:
    static constexpr int kMaxOutputLines = 20000;

    explicit RunConsole(QWidget* parent = nullptr);
    ~RunConsole() override;

    void run(const RunCommand& command);
    void stop();
    bool isRunning() const;
    void clear();
    /// 用上次的指令再跑一次（Ctrl+F5）/ Run the last command again (Ctrl+F5).
    void rerun();

signals:
    void locationActivated(const QString& path, int line, int column);
    void runningChanged(bool running);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void append(const QString& text, bool error);
    void insertPlain(QTextCursor& cursor, const QString& text, const QTextCharFormat& format);
    QTextCharFormat formatFor(const AnsiStyle& style, bool error) const;
    void onFinished(int exitCode, QProcess::ExitStatus status);
    void sendInput();
    bool jumpToLocation(const QString& line);

    QPlainTextEdit* output_;
    QLineEdit* input_;
    QToolButton* rerunButton_;
    QToolButton* stopButton_;
    QProcess* process_ = nullptr;
    RunCommand command_;
    // 每個管道各自解碼與解析，多位元組字元或跳脫序列被切開也不會亂
    // One decoder and parser per pipe, so a split multi-byte character or escape sequence stays intact.
    QStringDecoder stdoutDecoder_{QStringDecoder::Utf8};
    QStringDecoder stderrDecoder_{QStringDecoder::Utf8};
    AnsiParser stdoutAnsi_;
    AnsiParser stderrAnsi_;
    bool pendingCarriageReturn_ = false;
};

/// 執行面板：每個執行設定一個分頁，像 PyCharm 的 Run 工具視窗；同一設定再執行會先停掉上一次。
/// The Run panel: one tab per run configuration, like PyCharm's Run tool window; running the same
/// configuration again stops the previous run first.
class RunPanel : public QWidget {
    Q_OBJECT

public:
    explicit RunPanel(QWidget* parent = nullptr);

    void run(const QString& title, const RunCommand& command);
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

signals:
    void runRequested(const RunConfig& config);
    void editRequested();

private:
    void refresh();
    RunPanel* run_;
    TestsPanel* tests_;
    QTreeWidget* list_;
    QList<RunConfig> configs_;
};

}  // namespace je
