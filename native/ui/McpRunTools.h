#pragma once

#include "core/RunConfig.h"

#include <QJsonObject>

#include <functional>
#include <optional>

namespace je {

class BreakpointStore;
class DebugSession;
class SharedDebug;
struct TestSession;

int mcpWaitMilliseconds(const QJsonObject& arguments, int fallback = 0);
QString describeMcpTests(const TestSession& session, const QJsonObject& arguments);

struct McpRunProject {
    enum class Task { Tests, Debug };
    using Resolve = std::function<QString(const QString&)>;

    QString root;
    QList<RunConfig> configs;
    Resolve resolve;

    std::optional<RunConfig> select(Task task, const QJsonObject& arguments, QString& error) const;
};

/// MCP 指令共用一套偵錯流程。由呼叫端準備程序，視窗還能顯示求值的結果。
/// Both MCP transports use the same debug controls. The host prepares the launch and can display evaluations.
struct McpDebugTools {
    using Reply = std::function<void(const QJsonObject&)>;

    McpRunProject project;
    BreakpointStore* breakpoints;
    DebugSession* session;
    SharedDebug* shared;
    std::function<QString(const RunConfig&, const QStringList&)> launch;
    std::function<void(const QString&, bool, const QString&)> evaluated;
    std::function<void()> cancelPreparation;

    bool answer(const QString& name, const QJsonObject& arguments, const Reply& reply) const;

private:
    void start(const QJsonObject& arguments, const Reply& reply) const;
    void control(const QJsonObject& arguments, const Reply& reply) const;
    void evaluate(const QJsonObject& arguments, const Reply& reply) const;
    void changeBreakpoint(const QJsonObject& arguments, bool remove, const Reply& reply) const;
    void state(int frame, int wait, const Reply& reply, const QString& note = {}) const;
};

}  // namespace je
