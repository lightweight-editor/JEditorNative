#pragma once

#include <QProcess>
#include <QString>
#include <QStringDecoder>
#include <QStringList>
#include <QWidget>

class QPlainTextEdit;
class QToolButton;
class QLabel;

namespace je {

/// 執行程式並顯示輸出；在 Python 追蹤訊息的行上雙擊可跳到該處。
/// Runs a program and shows its output; double-clicking a Python traceback line jumps there.
class RunPanel : public QWidget {
    Q_OBJECT

public:
    static constexpr int kMaxOutputLines = 20000;

    explicit RunPanel(QWidget* parent = nullptr);
    ~RunPanel() override;

    void run(const QString& program, const QStringList& arguments, const QString& workingDirectory, const QString& title);
    void stop();
    bool isRunning() const;

signals:
    void locationActivated(const QString& path, int line, int column);
    void runningChanged(bool running);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void append(const QString& text, bool error);
    void onFinished(int exitCode, QProcess::ExitStatus status);

    QPlainTextEdit* output_;
    QLabel* title_;
    QToolButton* rerunButton_;
    QToolButton* stopButton_;
    QProcess* process_ = nullptr;
    // 每個管道各自解碼，多位元組字元被切在兩次讀取之間也不會變亂碼
    // One decoder per pipe, so a multi-byte character split across two reads is not garbled.
    QStringDecoder stdoutDecoder_{QStringDecoder::Utf8};
    QStringDecoder stderrDecoder_{QStringDecoder::Utf8};
    QString program_;
    QStringList arguments_;
    QString workingDirectory_;
    QString runTitle_;
};

}  // namespace je
