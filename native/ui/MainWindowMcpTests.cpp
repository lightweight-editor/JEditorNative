// MainWindow 的 MCP 測試工具：開始後立刻回傳編號，結果另外查詢；和使用者自己跑的測試走同一條路，也顯示在同一個視窗。
// The MCP test tools of MainWindow: a run answers with its number at once and its results are asked for later. It takes the same
// path as the user's own runs and shows in the same window.
#include "ui/MainWindow.h"

#include "core/McpProtocol.h"
#include "ui/CodeEditor.h"
#include "ui/TestsPanel.h"

#include <QDir>
#include <QJsonObject>
#include <QStatusBar>
#include <QTextDocument>
#include <QTimer>

#include <algorithm>
#include <optional>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
constexpr int kDefaultFailures = 20;
constexpr int kMaxFailures = 200;
constexpr int kMillisecondsPerSecond = 1000;

QString describeSession(const TestSession& session, int limit) {
    QString text = QStringLiteral("Run %1, \"%2\": ").arg(session.id).arg(session.title);
    if (session.state != TestSession::State::Finished) {
        return text + (session.state == TestSession::State::Preparing ? QStringLiteral("still being prepared.") : QStringLiteral("still running."))
               + QStringLiteral(" Ask again with wait_seconds.");
    }
    text += QStringLiteral("finished. ") + session.summary;
    if (const QString failures = failuresText(session.cases, limit); !failures.isEmpty()) {
        text += QStringLiteral("\n\n") + failures;
    }
    if (!session.output.isEmpty()) {
        text += QStringLiteral("\n\nThe end of the output:\n") + session.output;
    }
    return text;
}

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
    const int limit = std::clamp(arguments.value("limit").toInt(kDefaultFailures), 1, kMaxFailures);
    const auto answer = [this, id, limit, reply] {
        const std::optional<TestSession> session = tests_->session(id);
        reply(session ? mcpTextResult(describeSession(*session, limit))
                      : mcpTextResult(QStringLiteral("There is no such run. Its tab was closed or has been used for another run since."), true));
    };
    const std::optional<TestSession> session = tests_->session(id);
    if (stops && session && id > 0) {
        session->state == TestSession::State::Preparing ? tests_->abandon(id, tr("Stopped")) : tests_->stopTitled(session->title);
        reply(mcpTextResult(QStringLiteral("Asked run %1 to stop.").arg(id)));
        return true;
    }
    const int wait = stops ? 0 : std::clamp(arguments.value("wait_seconds").toInt(), 0, kMaxMcpWaitSeconds);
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
    timer->start(wait * kMillisecondsPerSecond);
    return true;
}

void MainWindow::startMcpTests(const QJsonObject& arguments, const McpReply& reply) {
    if (projectRoot_.isEmpty()) {
        reply(mcpTextResult(QStringLiteral("No project is open."), true));
        return;
    }
    const QString wanted = arguments.value("configuration").toString();
    const QString target = arguments.value("target").toString();
    RunConfig config;
    if (!wanted.isEmpty()) {
        QStringList names;
        const RunConfig* found = nullptr;
        for (const RunConfig& candidate : std::as_const(runConfigs_)) {
            if (isTestKind(candidate.kind)) {
                names.append(candidate.name);
                found = candidate.name == wanted ? &candidate : found;
            }
        }
        if (found == nullptr) {
            reply(mcpTextResult(QStringLiteral("There is no such test configuration. ")
                                    + (names.isEmpty() ? QStringLiteral("The user has saved none.") : QStringLiteral("These exist: ") + names.join(QStringLiteral(", "))), true));
            return;
        }
        config = *found;
    } else {
        // 節點 id 的檔案部分要在專案內 / The file part of a node id must be inside the project.
        const qsizetype names = target.indexOf(QStringLiteral("::"));
        const QString file = names < 0 ? target : target.left(names);
        const bool whole = names < 0 && (file.isEmpty() || QDir::cleanPath(file) == u'.');
        const QString path = whole ? projectRoot_ : mcpProjectPath(file);
        if (path.isEmpty() || !QFileInfo::exists(path)) {
            reply(mcpTextResult(QStringLiteral("The target is outside the project or does not exist."), true));
            return;
        }
        config = testConfig(names < 0 ? path : path + target.mid(names));
    }
    const int id = tests_->announce(config.name);
    statusBar()->showMessage(tr("An AI client started tests: %1").arg(config.name), kStatusMs);
    // 不把測試視窗帶到前面：代理可能就在使用者正看著的終端機裡 / The Tests window is not brought forward: the agent may be running
    // in the terminal the user is looking at.
    prepareCommand(config, [this, id, title = config.name](const RunCommand& command) { tests_->run(title, command, id); }, RunPlace::Project,
                   [this, id](const QString& reason) { tests_->abandon(id, reason); });
    reply(mcpTextResult(QStringLiteral("Started run %1, \"%2\". Read its results with get_test_results.").arg(id).arg(config.name) + unsavedNote()));
}

}  // namespace je
