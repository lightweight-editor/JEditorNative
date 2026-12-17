#pragma once

#include <QByteArray>
#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

class QThread;
class QWinEventNotifier;

namespace je {

/// 依 Windows 的 CommandLineToArgvW 規則把參數清單接成一行命令（必要時加引號、跳脫反斜線）。
/// Join an argument list into one command line by Windows' CommandLineToArgvW rules (quoting and
/// escaping backslashes where needed), so no shell is ever involved.
QString windowsCommandLine(const QStringList& arguments);

/// 在虛擬終端機（Windows ConPTY）裡執行的程式。讀取在背景執行緒阻塞等待，不輪詢。
/// A program running in a pseudo terminal (Windows ConPTY). Reading blocks on a worker thread;
/// nothing polls.
class PtyProcess : public QObject {
    Q_OBJECT

public:
    explicit PtyProcess(QObject* parent = nullptr);
    ~PtyProcess() override;

    PtyProcess(const PtyProcess&) = delete;
    PtyProcess& operator=(const PtyProcess&) = delete;

    /// 以參數清單啟動（第一個是程式），失敗時回傳 false 並填入原因。
    /// Start from an argument list (the program first); false with a reason on failure.
    bool start(const QStringList& command, const QString& workingDirectory, const QProcessEnvironment& environment,
               int columns, int rows, QString* error);
    void write(const QByteArray& bytes);
    void resize(int columns, int rows);
    /// 關掉虛擬終端機（附在上面的程式都會收到關閉事件），再結束殼層 / Close the console, then end the shell.
    void terminate();
    bool isRunning() const { return running_; }

signals:
    void dataReceived(const QByteArray& bytes);
    void finished(int exitCode);

private:
    bool createConsole(int columns, int rows);
    bool spawn(const QStringList& command, const QString& workingDirectory, const QProcessEnvironment& environment);
    void startReader();
    void onProcessExited();
    void closeConsole();
    void releaseHandles();

    // Windows 的 HANDLE 與 HPCON 都是指標；放 void* 讓標頭不必引入 windows.h
    // Windows HANDLEs and HPCON are pointers; void* keeps windows.h out of this header.
    void* console_ = nullptr;
    void* process_ = nullptr;
    void* inputWrite_ = nullptr;
    void* outputRead_ = nullptr;
    QThread* reader_ = nullptr;
    QWinEventNotifier* exitNotifier_ = nullptr;
    bool running_ = false;
};

}  // namespace je
