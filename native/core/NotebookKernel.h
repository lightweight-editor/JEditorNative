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
    void stop();

signals:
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
