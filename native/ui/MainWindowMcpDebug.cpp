#include "ui/MainWindow.h"

#include "core/FrameworkRun.h"
#include "ui/DebugPanel.h"
#include "ui/McpRunTools.h"
#include "ui/RunJobs.h"
#include "ui/SharedDebug.h"

#include <QStatusBar>

namespace je {

namespace {

constexpr int kStatusMs = 5000;

}  // namespace

bool MainWindow::answerMcpDebug(const QString& name, const QJsonObject& arguments, const McpReply& reply) {
    const auto launch = [this](const RunConfig& config, const QStringList& filters) {
        statusBar()->showMessage(tr("An AI client started debugging: %1").arg(config.name), kStatusMs);
        prepareCommand(configForDebugger(config), [this, config, filters](const RunCommand& command) {
            if (debugSession_->isActive()) {
                sharedDebug_->abandon(QStringLiteral("The user started another session."));
                return;
            }
            DebugLaunch request = debugLaunch(projectRoot_, config, command);
            request.exceptionFilters = filters;
            startDebugging(request, true);
        }, RunPlace::Project, [this](const QString& reason) { sharedDebug_->abandon(reason); });
        return unsavedNote();
    };
    const auto evaluated = [this](const QString& expression, bool ok, const QString& result) {
        debugPanel_->showEvaluation(tr("AI client: %1").arg(expression), ok, result);
    };
    const McpRunProject project{projectRoot_, runConfigs_, [this](const QString& path) { return mcpProjectPath(path); }};
    const McpDebugTools tools{project, breakpoints_, debugSession_, sharedDebug_, launch, evaluated, {}};
    return tools.answer(name, arguments, reply);
}

}  // namespace je
