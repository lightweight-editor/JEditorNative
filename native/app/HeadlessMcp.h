#pragma once

#include "core/McpProtocol.h"

#include <QHash>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

namespace je {

class CheckpointQueue;
class HeadlessCode;
class HeadlessRun;

class HeadlessMcp final : public QObject {
public:
    using Reply = std::function<void(const QJsonObject&)>;
    enum class Transport { Stdio, Http };

    HeadlessMcp(QString root, McpAccess access);
    ~HeadlessMcp() override;
    void receive(Transport transport, const QByteArray& line, const Reply& send);
    void close();

private:
    using Key = QPair<Transport, QJsonValue>;
    struct Call {
        std::shared_ptr<std::atomic_bool> cancelled;
        Reply reply;
    };

    void call(Transport transport, const McpDecision& request, const Reply& send);
    void dispatch(const QString& name, QJsonObject arguments, const Call& call);
    void files(const QString& name, const QJsonObject& arguments, const Call& call);
    void review(const QString& name, const QJsonObject& arguments, const Call& call);
    void exitIfIdle();

    QString root_;
    McpAccess access_;
    CheckpointQueue* checkpoints_;
    HeadlessCode* code_;
    HeadlessRun* runs_ = nullptr;
    QStringList open_;
    int line_ = 1;
    QHash<Key, Call> pending_;
    bool stopped_ = false;
};

}  // namespace je
