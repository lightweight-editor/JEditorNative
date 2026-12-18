#pragma once

#include <QJsonArray>
#include <QObject>

class QProcess;

namespace je {

/// 一個筆記本共用同一個 Python 核心，同時只送一個儲存格。
/// One persistent kernel per notebook. Only one cell may be in flight.
class NotebookKernel : public QObject {
    Q_OBJECT

public:
    explicit NotebookKernel(QObject* parent = nullptr);
    ~NotebookKernel() override;
    bool active() const { return process_ != nullptr; }
    int replyBytes() const { return replyBytes_; }
    bool execute(const QString& interpreter, const QString& folder, const QString& source);
    /// 回覆儲存格裡 input() 的提示 / Answer the prompt of an input() call in the running cell.
    bool provideInput(const QString& text);
    /// 把互動元件的變更送給核心 / Send an interactive widget's change to the kernel.
    bool sendComm(const QString& commId, const QJsonObject& data, const QJsonArray& buffers = {});
    /// 在核心裡執行編輯器自己的輔助程式碼（不留歷史、不產生輸出）；只在沒有儲存格執行時可用
    /// Run the editor's own helper code in the kernel (no history, no outputs); only while no cell runs.
    bool runSilently(const QString& source);
    void stop();

signals:
    void inputRequested(const QString& prompt, bool password);
    /// 核心的 comm_open、comm_msg、comm_close（互動元件）/ A comm_open, comm_msg or comm_close from the kernel (widgets).
    void commReceived(const QString& kind, const QJsonObject& content);
    void silentFinished(bool ok, const QString& error);
    void completed(const QJsonArray& outputs, const QJsonValue& executionCount, bool ok);
    void failed(const QString& error);
    void shutdownFinished();

private:
    void start(const QString& interpreter, const QString& folder);
    void readOutput();
    void drainLines();
    void accept(const QJsonObject& packet);
    void fail(const QString& message);

    QProcess* process_ = nullptr;
    QByteArray buffer_;
    bool busy_ = false;
    bool decoding_ = false;
    bool silentBusy_ = false;
    int replyBytes_ = 0;
};

}  // namespace je
