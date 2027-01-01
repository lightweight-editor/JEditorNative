#pragma once

#include "core/ConsoleProcess.h"
#include "core/FrameworkRun.h"
#include "core/ProjectLayout.h"
#include "core/PytestResults.h"
#include "core/RunConfig.h"

#include <functional>

class QObject;

namespace je {

class FileIndex;
struct DebugLaunch;

inline constexpr char kRunConfigsKey[] = "runConfigs";

struct PreparedTests {
    ConsoleDirectory directory;
    TestInvocation invocation;
};

QString testReportPath(const ConsoleDirectory& directory);
QFuture<PreparedTests> prepareTests(const QStringList& arguments, QStringList targets = {});

/// target 是檔案、資料夾或節點 id / target is a file, a folder or a node id.
RunConfig testConfig(const QString& target);
DebugLaunch debugLaunch(const QString& root, const RunConfig& config, const RunCommand& command);

struct RunPreparation {
    RunConfig config;
    ProjectLayout layout;
    QStringList discovered;
    std::function<QString(QProcessEnvironment&)> setupPlots;
    /// 遠端專案的主機；有的話指令在那裡執行 / A remote project's host; when set the command runs there.
    std::optional<RemoteHost> remote{};
};

struct PreparedRun {
    RunCommand command;
    QString plotFolder;
    QString error;
    bool needsPython = false;
};

QString resolveProjectPython(const QString& root, const QStringList& discovered);
QObject* discoverRunConfigs(QObject* owner, FileIndex* index, const QString& root, std::function<void(RunImport)> ready);
/// 在背景找專案裡的 Django、Flask 與 FastAPI 應用程式 / Look for the project's Django, Flask and FastAPI apps in the background.
QObject* detectFrameworks(QObject* owner, FileIndex* index, const QString& root, std::function<void(FrameworkScan)> ready);
void prepareRun(QObject* owner, FileIndex* index, RunPreparation request, std::function<void(PreparedRun)> ready);

}  // namespace je
