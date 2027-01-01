// MainWindow 的審查視窗：開在編輯器區，大小才夠看並排差異。
// The review window of MainWindow. It opens in the editor area, where a side-by-side diff has enough room.
#include "ui/MainWindow.h"
#include "ui/AgentHandoffDialog.h"

#include "core/Checkpoints.h"
#include "core/FileIndex.h"
#include "core/GitRepository.h"
#include "core/LanguageServers.h"
#include "core/LaunchRequest.h"
#include "core/McpProtocol.h"
#include "core/McpReview.h"
#include "core/OwnEdits.h"
#include "core/Review.h"
#include "core/ReviewComments.h"
#include "core/Settings.h"
#include "core/WorktreeOverview.h"
#include "ui/CodeEditor.h"
#include "ui/CodeQueries.h"
#include "ui/CoveragePanel.h"
#include "ui/GitIntegration.h"
#include "ui/LspManager.h"
#include "ui/ReviewPanel.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"
#include "ui/TestsPanel.h"
#include "ui/ToolWindows.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonObject>
#include <QMenu>
#include <QStatusBar>
#include <QTextDocument>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kMessageMs = 6000;

QJsonObject commentStorageError() {
    return mcpTextResult(QStringLiteral("Review comments need attention in the editor. Ask the user to check Review."), true);
}

}  // namespace

void MainWindow::addReviewActions(QMenu* git) {
    QAction* first = git->actions().value(0);
    QAction* action = addAction(git, tr("Review Changes"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_K), [this] { showReview(); });
    git->removeAction(action);
    git->insertAction(first, action);
    toolWindows_->link(QStringLiteral("review"), action, tr("Review"));
}

void MainWindow::recordOwnChanges(const QString& path, const QList<SavedText>& saves) {
    // 存檔後馬上關掉視窗也不能漏記 / Closing the window right after saving must not lose it.
    checkpoints_->keep([path, saves](const CheckpointStore& store, const QString&) { recordSaves(store, path, saves); });
}

QString MainWindow::reviewedPath(const QString& path) const {
    const GitRepository* repository = git_->repository();
    return repository->isValid() ? repository->absolutePath(path) : QDir::cleanPath(QDir(projectRoot_).filePath(path));
}

void MainWindow::findReviewProblems(const QString& path, const QString& text, const std::function<void(const QList<Diagnostic>&, bool)>& ready) {
    const QString file = reviewedPath(path);
    // 沒有伺服器的檔案不必說「沒檢查」/ A file without a server needs no "not checked".
    if (lsp_->clientFor(languageIdForPath(file)) == nullptr) {
        return;
    }
    codeQueries()->problems({file}, [text, ready](const QList<CodeQueries::Problems>& checked) {
        const CodeQueries::Problems result = checked.value(0);
        const bool same = reviewText(result.text.toUtf8()) == text;
        ready(same ? result.items : QList<Diagnostic>(), same && result.unfinished.isEmpty());
    });
}

QList<CoverageMark> MainWindow::reviewCoverage(const QString& path, bool* outdated) const {
    const QString file = reviewedPath(path);
    const auto marks = coverageMarks_.constFind(pathKey(file));
    if (marks == coverageMarks_.cend()) {
        return {};
    }
    *outdated = QFileInfo(file).lastModified() > coveragePanel_->measured();
    return *outdated ? QList<CoverageMark>() : *marks;
}

ReviewPanel* MainWindow::reviewPanel() {
    if (review_ != nullptr) {
        return review_;
    }
    ReviewPanel::Hooks hooks;
    hooks.openFile = [this](const QString& path, int line) { openLocation(reviewedPath(path), {line, 0}); };
    hooks.hasUnsavedChanges = [this](const QString& path) {
        const CodeEditor* editor = editorForPath(reviewedPath(path));
        return editor != nullptr && editor->document()->isModified();
    };
    hooks.sendToAgent = [this](const QString& text) { sendToAgent(text); };
    hooks.problems = [this](const QString& path, const QString& text, const ReviewPanel::ProblemsReady& ready) { findReviewProblems(path, text, ready); };
    hooks.coverage = [this](const QString& path, bool* outdated) { return reviewCoverage(path, outdated); };
    review_ = new ReviewPanel(checkpoints_, comments_, std::move(hooks), this);
    connect(review_, &ReviewPanel::handoffConfirmed, this, [this](int number, const QString& tree, const QDateTime& when) {
        if (handoff_) {
            handoff_->rememberReview(number, tree, when);
        }
    });
    connect(review_, &ReviewPanel::handoffInspected, this, [this](int number, const QString& tree, int unseen, int outside, int reconsider) {
        if (handoff_) {
            handoff_->inspected(number, tree, unseen, outside, reconsider);
        }
    });
    connect(review_, &ReviewPanel::draftRequested, this, [this](const QList<int>& ids) { handoffDialog()->addComments(ids); });
    connect(review_, &ReviewPanel::workflowRequested, this, [this](const QList<int>& ids) {
        const auto& files = review_->review().files;
        const auto index = review_->currentFile();
        const auto path = ids.isEmpty() && index >= 0 && index < files.size() ? files.at(index).change.path : QString();
        handoffDialog()->useWorkflow(ids, path);
    });
    connect(coveragePanel_, &CoveragePanel::selectionChanged, review_, &ReviewPanel::coverageChanged);
    toolWindows_->addPanel(QStringLiteral("review"), review_, tr("Review"));
    connect(review_, &ReviewPanel::message, this, [this](const QString& text) { statusBar()->showMessage(text, kMessageMs); });
    return review_;
}

void MainWindow::answerReviewComments(std::function<void(const QJsonObject&)> reply) {
    if (projectRoot_.isEmpty()) {
        reply(mcpTextResult(QStringLiteral("No project is open."), true));
        return;
    }
    comments_->whenLoaded(this, [this, reply = std::move(reply)] {
        if (!comments_->storageError().isEmpty()) {
            reply(commentStorageError());
            return;
        }
        auto answer = std::make_shared<QJsonObject>();
        checkpoints_->run(this, [comments = comments_->comments(), answer](const CheckpointStore& store, const QString&) {
            *answer = mcpReviewComments(store, comments);
        }, [this, answer, reply] {
            if (!comments_->storageError().isEmpty()) {
                reply(commentStorageError());
                return;
            }
            reply(*answer);
        });
    });
}

void MainWindow::resolveReviewComment(const QJsonObject& arguments, std::function<void(const QJsonObject&)> reply) {
    comments_->whenLoaded(this, [this, response = McpCommentReply(arguments), reply = std::move(reply)] {
        if (!comments_->storageError().isEmpty()) {
            reply(commentStorageError());
            return;
        }
        if (const QString error = response.refusal(comments_->find(response.id)); !error.isEmpty()) {
            reply(mcpTextResult(error, true));
            return;
        }
        comments_->setHandled(response.id, true, response.note, [this, reply](bool saved) {
            if (!saved) {
                reply(mcpTextResult(QStringLiteral("The reply is in the editor but could not be saved. Ask the user to check Review."), true));
                return;
            }
            reply(mcpTextResult(QStringLiteral("Reported to the user. Open comments left: %1").arg(comments_->openCount())));
        });
    });
}

void MainWindow::reviewProject(const QString& folder) {
    const LaunchRequest request{QDir::cleanPath(folder), 0, true};
    if (MainWindow* window = findProjectWindow(request.path)) {
        window->answer(request);
        return;
    }
    // 可能開在另一個行程；等它回應時不能卡住畫面 / It may be open in another process, and waiting for that must not block the window.
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, folder = request.path] {
        watcher->deleteLater();
        if (!watcher->result()) {
            openProjectWindow(folder)->showReview();
        }
    });
    watcher->setFuture(QtConcurrent::run([request, instances = QDir(configDirectory()).filePath(QStringLiteral("instances"))] {
        return ProjectInstance::handOver(instances, request);
    }));
}

void MainWindow::recordTests(int session) {
    const std::optional<TestSession> run = tests_->session(session);
    if (!run || !run->complete || run->subset || !run->currentProject) {
        return;
    }
    TestRecord record{run->title, 0, 0, run->began};
    for (const TestCaseResult& test : run->cases) {
        record.passed += test.outcome == TestCaseResult::Outcome::Passed ? 1 : 0;
        record.failed += test.outcome == TestCaseResult::Outcome::Failed || test.outcome == TestCaseResult::Outcome::Error ? 1 : 0;
    }
    checkpoints_->run(nullptr, [record](const CheckpointStore& store, const QString&) {
        if (store.isValid()) {
            saveTestRecord(store, record);
        }
    });
}

void MainWindow::showReview() {
    ReviewPanel* panel = reviewPanel();
    // 視窗還沒畫出來就先讀，啟動時能早一點看到差異 / Reading starts before the window is drawn, which shows the differences sooner.
    if (!panel->isLoading()) {
        panel->refresh();
    }
    focusReview(panel);
}

void MainWindow::focusReview(ReviewPanel* panel) {
    showToolPanel(panel);
    panel->setFocus(Qt::ShortcutFocusReason);
}

}  // namespace je
