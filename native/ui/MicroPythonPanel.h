#pragma once

#include "core/AnsiText.h"
#include "core/MicroPython.h"

#include <QPointer>
#include <QStringDecoder>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <memory>

class QComboBox;
class QPlainTextEdit;
class QProcess;
class QTemporaryDir;
class QAction;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

/// MicroPython 工具視窗：透過官方的 mpremote（以專案直譯器執行 `python -m mpremote`）操作 Raspberry Pi Pico、
/// ESP32 等開發板：列出序列埠、在板子上執行目前的檔案、上傳檔案或整個專案、瀏覽與管理板子上的檔案、重設，
/// 以及在終端機開 REPL。編輯器本身不連結序列埠模組；一次只跑一個 mpremote 程序。
/// The MicroPython tool window: drives Raspberry Pi Pico, ESP32 and other boards through the official
/// mpremote, run as `python -m mpremote` with the project interpreter. It lists serial ports, runs the
/// current file on the board, uploads a file or the project, browses and manages the board's files,
/// resets it and opens its REPL in the Terminal. The editor links no serial-port module; one mpremote
/// process runs at a time.
class MicroPythonPanel final : public QWidget {
    Q_OBJECT

public:
    /// 目前的編輯器：路徑、文字（含未儲存的修改）與專案根目錄 / The current editor: path, text (unsaved
    /// changes included) and the project root.
    struct Context {
        QString filePath;
        QString text;
        QString projectRoot;
    };

    /// python 回傳專案直譯器（空白表示沒有）；command 不是空的時取代 `<python> -m mpremote`，給測試用替身程式。
    /// python returns the project interpreter (empty when there is none); a non-empty command replaces
    /// `<python> -m mpremote`, so tests can pass a stand-in.
    MicroPythonPanel(std::function<QString()> python, std::function<Context()> context, QStringList command = {},
                     QWidget* parent = nullptr);
    ~MicroPythonPanel() override;

    void refreshDevices();
    void refreshFiles();
    /// 把編輯器的文字存到暫存檔，再以 `mpremote run` 在板子上執行 / Saves the editor's text to a temporary file
    /// and runs it on the board with `mpremote run`.
    void runCurrentFile();
    /// 上傳到板子的根目錄，保留檔名 / Uploads to the board's root, keeping the file name.
    void uploadCurrentFile();
    /// 確認後上傳專案的 .py 檔並保留資料夾 / After confirmation, uploads the project's .py files keeping folders.
    void uploadProject();
    /// 停止目前的程序；正在執行程式時再軟重設，讓板子上的程式也停下來。
    /// Stops the current process; while a program runs, a soft reset then stops it on the board too.
    void stop();
    void resetBoard();
    /// 要求在終端機開板子的 REPL / Asks for the board's REPL in the Terminal.
    void openRepl();
    void downloadTo(const QString& remote, const QString& local);
    /// 先請使用者確認 / Asks the user first.
    void removeRemote(const QString& remote, bool directory);
    /// 選擇或輸入的裝置；沒有時是 "auto" / The chosen or typed device; "auto" when there is none.
    QString port() const;
    bool busy() const;

signals:
    void message(const QString& text);
    /// 找不到專案直譯器 / No project interpreter was found.
    void pythonMissing();
    /// 使用者同意為這個直譯器安裝 mpremote / The user agreed to install mpremote for this interpreter.
    void installRequested(const QString& python);
    void replRequested(const QStringList& command, const QString& title);

protected:
    void showEvent(QShowEvent* event) override;

private:
    using Done = std::function<void(bool ok, const QString& output)>;
    struct Job {
        QStringList command;
        /// true：輸出即時顯示；false：收集起來交給 done / true: output is shown as it comes; false: it is collected for done.
        bool stream = false;
        /// 0 表示不逾時（板子上的程式可能一直跑）/ 0 means no timeout: a program on the board may run forever.
        int timeoutMs = 0;
        /// 停止時軟重設板子 / Soft-reset the board when stopped.
        bool interruptOnStop = false;
        Done done;
    };

    QWidget* createDeviceBar();
    QWidget* createFilesPane();
    void withMpremote(std::function<void()> next);
    void checkMpremote(const QString& python, std::function<void()> next);
    void offerInstall(const QString& python);
    void start(Job job);
    void onOutput();
    void finishJob(bool ok);
    void softReset();
    void runMpremote(const QStringList& arguments, bool stream, int timeoutMs, Done done);
    void showDevices(const QList<MicroPythonDevice>& devices);
    void loadDirectory(const QString& directory);
    void fillDirectory(const QString& directory, const QList<MicroPythonEntry>& entries);
    QTreeWidgetItem* itemForPath(const QString& path) const;
    void onItemExpanded(QTreeWidgetItem* item);
    void downloadSelected();
    void removeSelected();
    void confirmProjectUpload(const MicroPythonProjectFiles& files);
    void runUploadBatch(qsizetype index);
    QString writeTemporary(const Context& context);
    bool ready();
    bool checkPort(const QStringList& arguments);
    void appendOutput(const QString& text);
    void updateButtons();

    std::function<QString()> python_;
    std::function<Context()> context_;
    /// 實際執行的 mpremote 指令（程式與前置參數）/ The mpremote command in use: program and leading arguments.
    QStringList mpremote_;
    bool fixedCommand_;
    QString checkedPython_;
    QComboBox* devices_;
    QTreeWidget* files_ = nullptr;
    QPlainTextEdit* output_;
    QAction* refresh_ = nullptr;
    QAction* run_ = nullptr;
    QAction* upload_ = nullptr;
    QAction* uploadProject_ = nullptr;
    QAction* stop_ = nullptr;
    QAction* reset_ = nullptr;
    QAction* repl_ = nullptr;
    QAction* refreshFiles_ = nullptr;
    QAction* download_ = nullptr;
    QAction* remove_ = nullptr;
    QPointer<QProcess> process_;
    /// 已要求停止、還在結束中的程序；結束前序列埠仍被占用 / A process asked to stop that is still exiting;
    /// it holds the serial port until it ends.
    QPointer<QProcess> stopping_;
    Done done_;
    bool stream_ = false;
    bool interruptOnStop_ = false;
    bool failed_ = false;
    QString collected_;
    QStringDecoder decoder_{QStringDecoder::Utf8};
    AnsiParser ansi_;
    QList<QStringList> uploadBatches_;
    std::unique_ptr<QTemporaryDir> temporary_;
    bool shownOnce_ = false;
};

}  // namespace je
