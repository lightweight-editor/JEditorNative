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
    /// 停掉目前分頁的程式 / Stop the program of the current tab.
    void stop();
    bool isRunning() const;

signals:
    void locationActivated(const QString& path, int line, int column);
    void runningChanged(bool anyRunning);

private:
    RunConsole* consoleFor(const QString& title);
    void closeConsole(int index);

    QTabWidget* tabs_;
};

}  // namespace je
