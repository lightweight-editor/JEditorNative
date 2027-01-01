// MainWindow 的 MCP 測試工具：開始後立刻回傳編號，結果另外查詢；和使用者自己跑的測試走同一條路，也顯示在同一個視窗。
// The MCP test tools of MainWindow: a run answers with its number at once and its results are asked for later. It takes the same
// path as the user's own runs and shows in the same window.
#include "ui/MainWindow.h"

#include "core/McpProtocol.h"
#include "ui/CodeEditor.h"
#include "ui/McpRunTools.h"
#include "ui/TestsPanel.h"

#include <QDir>
#include <QJsonObject>
#include <QStatusBar>
#include <QTextDocument>
#include <QTimer>

#include <optional>

namespace je {

namespace {

constexpr int kStatusMs = 5000;

}  // namespace

QString MainWindow::unsavedNote() const {
    QStringList unsaved;
    for (const CodeEditor* editor : editors()) {
        if (!editor->filePath().isEmpty() && editor->document()->isModified()) {
            unsaved.append(QDir(projectRoot_).relativeFilePath(editor->filePath()));
        }
    }
    return unsaved.isEmpty() ? QString()
                             : QStringLiteral("\nThe user has unsaved changes in these files, and the versions on disk are used: ") + unsaved.join(QStringLiteral(", "));
}

bool MainWindow::answerMcpTests(const QString& name, const QJsonObject& arguments, const McpReply& reply) {
    if (name == QLatin1String("run_tests")) {
        startMcpTests(arguments, reply);
        return true;
    }
    const bool stops = name == QLatin1String("stop_tests");
    if (!stops && name != QLatin1String("get_test_results")) {
        return false;
    }
    const int id = arguments.value("run_id").toInt();
    const auto answer = [this, id, arguments, reply] {
        const std::optional<TestSession> session = tests_->session(id);
        reply(session ? mcpTextResult(describeMcpTests(*session, arguments))
                      : mcpTextResult(QStringLiteral("There is no such run. Its tab was closed or has been used for another run since."), true));
    };
    const std::optional<TestSession> session = tests_->session(id);
    if (stops && session && id > 0) {
        session->state == TestSession::State::Preparing ? tests_->abandon(id, tr("Stopped")) : tests_->stopTitled(session->title);
        reply(mcpTextResult(QStringLiteral("Asked run %1 to stop.").arg(id)));
        return true;
    }
    const int wait = stops ? 0 : mcpWaitMilliseconds(arguments);
    if (!session || session->state == TestSession::State::Finished || wait == 0) {
        answer();
        return true;
    }
    // 等到結束或時間到，先發生的回答一次 / Answer once, when the run ends or time is up, whichever comes first.
    auto* waiting = new QObject(this);
    const auto settle = [waiting, answer] {
        waiting->disconnect();
        waiting->deleteLater();
        answer();
    };
    auto* timer = new QTimer(waiting);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, waiting, settle);
    connect(tests_, &TestsPanel::sessionSettled, waiting, [timer, settle, watched = session->id](int settled) {
        if (settled == watched && timer->isActive()) {
            timer->stop();
            settle();
        }
    });
    timer->start(wait);
    return true;
}

void MainWindow::startMcpTests(const QJsonObject& arguments, const McpReply& reply) {
    const McpRunProject project{projectRoot_, runConfigs_, [this](const QString& path) { return mcpProjectPath(path); }};
    QString error;
    const auto config = project.select(McpRunProject::Task::Tests, arguments, error);
    if (!config) {
        reply(mcpTextResult(error, true));
        return;
    }
    const int id = tests_->announce(config->name);
    statusBar()->showMessage(tr("An AI client started tests: %1").arg(config->name), kStatusMs);
    // 不把測試視窗帶到前面：代理可能就在使用者正看著的終端機裡 / The Tests window is not brought forward: the agent may be running
    // in the terminal the user is looking at.
    prepareCommand(*config, [this, id, title = config->name](const RunCommand& command) { tests_->run(title, command, id); }, RunPlace::Project,
                   [this, id](const QString& reason) { tests_->abandon(id, reason); });
    reply(mcpTextResult(QStringLiteral("Started run %1, \"%2\". Read its results with get_test_results.").arg(id).arg(config->name) + unsavedNote()));
}

}  // namespace je
