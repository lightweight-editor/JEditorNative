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
    void stop();

signals:
    void inputRequested(const QString& prompt, bool password);
    void completed(const QJsonArray& outputs, const QJsonValue& executionCount, bool ok);
    void failed(const QString& error);
    void shutdownFinished();

private:
    void start(const QString& interpreter, const QString& folder);
    void readOutput();
    void accept(const QJsonObject& packet);
    void fail(const QString& message);

    QProcess* process_ = nullptr;
    QByteArray buffer_;
    bool busy_ = false;
    int replyBytes_ = 0;
};

}  // namespace je
