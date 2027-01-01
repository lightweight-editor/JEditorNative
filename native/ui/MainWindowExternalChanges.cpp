// MainWindow 對外部修改的反應：終端機、git 或 AI 代理改了檔案，語言伺服器與檔案清單都要跟上。
// How MainWindow reacts to changes made elsewhere: when a terminal, git or an AI agent changes files, the language
// servers and the file list have to follow.
#include "ui/AgentMonitor.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/AgentWorkflows.h"
#include "ui/TestsPanel.h"
#include "ui/AgentPanel.h"
#include "ui/AgentWatch.h"
#include "ui/MainWindow.h"

#include "core/Checkpoints.h"
#include "core/FileIndex.h"
#include "core/GitRepository.h"
#include "core/LaunchRequest.h"
#include "core/ProjectWatcher.h"
#include "core/ReviewComments.h"
#include "core/Settings.h"
#include "ui/GitIntegration.h"
#include "ui/LspManager.h"
#include "ui/McpBridge.h"
#include "ui/ReviewPanel.h"

#include <QDir>
#include <QGuiApplication>
#include <QStatusBar>

#include <utility>

namespace je {

namespace {

constexpr int kMessageMs = 8000;

}  // namespace

void MainWindow::createExternalChanges() {
    auto* watcher = new ProjectWatcher(this);
    checkpoints_ = new CheckpointQueue(QDir(configDirectory()).filePath(QStringLiteral("checkpoints")), this);
    tests_->setHandoffChecks(checkpoints_, [this] { return !unsavedNote().isEmpty(); });
    tests_->setIntegrationContext([this] { return projectRoot_; }, [this] { return git_->repository()->status().branch; },
                                  [this] { return unsavedNote(); });
    comments_ = new ReviewCommentStore(checkpoints_, this);
    // 等寫入回呼及 MCP 回覆完成，再執行最後一次離開請求。
    // Resume the latest leave request after the write callback and the MCP reply.
    connect(comments_, &ReviewCommentStore::storageChanged, this, [this] {
        if (afterCommentSave_ && !comments_->saving()) {
            auto resume = std::exchange(afterCommentSave_, {});
            resume();
        }
    }, Qt::QueuedConnection);
    connect(comments_, &ReviewCommentStore::problem, this, [this](const QString& text) { statusBar()->showMessage(text, kMessageMs); });
    connect(comments_, &ReviewCommentStore::handled, this, [this](const ReviewComment& comment) {
        statusBar()->showMessage(tr("The comment on %1, line %2 was dealt with: %3").arg(comment.path).arg(comment.line).arg(comment.note), kMessageMs);
    });
    instance_ = new ProjectInstance(QDir(configDirectory()).filePath(QStringLiteral("instances")), fileWatcher_, this);
    connect(instance_, &ProjectInstance::requested, this, &MainWindow::answer);
    createAgentMonitor();
    const auto follow = [this, watcher] {
        watcher->setLayout(fileIndex_->layout());
        instance_->claim(projectRoot_);
        agents_->setProject(projectRoot_);
        agentWatch_->setProject(projectRoot_);
        if (auto* panel = findChild<AgentPanel*>()) {
            panel->setProject(projectRoot_);
        }
        updateMcpStatus();
        if (checkpoints_->project() != projectRoot_) {
            if (mcp_ != nullptr) {
                mcp_->dropClients();
            }
            if (workflows_) {
                workflows_->shutdown();
                workflows_->deleteLater();
                workflows_ = nullptr;
            }
            if (handoff_) {
                handoff_->reject();
                handoff_->deleteLater();
                handoff_ = nullptr;
            }
            if (tests_) {
                tests_->resetHandoffProject();
            }
            checkpoints_->setProject(projectRoot_);
            checkpoints_->scheduleAutomatic();
            afterCommentSave_ = {};
            comments_->reset();
            if (review_ != nullptr) {
                review_->reset();
            }
        }
    };
    connect(fileIndex_, &FileIndex::projectChanged, watcher, follow);
    fileIndex_->setTouchedSource([watcher] { return watcher->take(); });
    connect(watcher, &ProjectWatcher::activity, this, [this] { fileIndex_->detectChanges(); });
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && !projectRoot_.isEmpty()) {
            fileIndex_->verify();
        }
    });
    connect(fileIndex_, &FileIndex::externalChanges, this, [this](const ProjectChanges& changes) {
        lsp_->reportFileChanges(changes);
        git_->repository()->scheduleQuietRefresh();
        checkpoints_->scheduleAutomatic();
        if (handoff_) {
            handoff_->invalidateTeamReview();
        }
        if (review_ != nullptr) {
            review_->filesChanged();
        }
    });
}

}  // namespace je
