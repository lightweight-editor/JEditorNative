#pragma once

#include "ui/McpRunTools.h"

#include <QMap>
#include <QObject>

namespace je {

class HeadlessTest;

class HeadlessRun final : public QObject {
public:
    HeadlessRun(const QString& root, McpRunProject::Resolve resolve, QObject* parent);
    bool answer(const QString& name, const QJsonObject& arguments, const McpDebugTools::Reply& reply);
    void shutdown(std::function<void()> done);

private:
    void startTests(const QJsonObject& arguments, const McpDebugTools::Reply& reply);
    void startDebugging(const RunConfig& config, const QStringList& filters);
    void cancelDebugPreparation();

    McpRunProject project_;
    BreakpointStore* breakpoints_;
    DebugSession* debug_;
    SharedDebug* shared_;
    QObject* preparing_ = nullptr;
    int nextId_ = 1;
    QMap<int, HeadlessTest*> runs_;
};

}  // namespace je
