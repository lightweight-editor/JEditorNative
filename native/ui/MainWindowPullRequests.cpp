// MainWindow 的 GitHub Pull Requests 工具視窗：第一次使用才建立，全部透過使用者已登入的 gh CLI。
// MainWindow's GitHub Pull Requests tool window: created on first use, everything through the user's
// signed-in gh CLI.

#include "ui/MainWindow.h"

#include "core/ReviewComments.h"
#include "ui/GitIntegration.h"
#include "ui/PullRequestsPanel.h"
#include "ui/ToolWindows.h"

#include <QMenu>
#include <QStatusBar>
#include <QTabWidget>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;

}  // namespace

// PyCharm 在這裡沒有預設快捷鍵 / PyCharm has no default shortcuts here.
void MainWindow::addPullRequestActions(QMenu* gitMenu, QMenu* view) {
    if (view != nullptr) {
        toolWindows_->link(QStringLiteral("pullRequests"), addAction(view, tr("Pull Requests"), QKeySequence(), [this] { showPullRequests(false); }));
    }
    if (gitMenu != nullptr) {
        addAction(gitMenu, tr("View Pull Requests"), QKeySequence(), [this] { showPullRequests(false); });
        addAction(gitMenu, tr("Create Pull Request…"), QKeySequence(), [this] { showPullRequests(true); });
    }
}

void MainWindow::showPullRequests(bool create) {
    auto* panel = findChild<PullRequestsPanel*>();
    if (panel == nullptr) {
        panel = new PullRequestsPanel(git_->repository(), [this](std::function<void()> resume) { return saveAll(std::move(resume)); },
                                      {}, bottomTabs_);
        toolWindows_->addPanel(QStringLiteral("pullRequests"), panel, tr("Pull Requests"));
        connect(panel, &PullRequestsPanel::sendRequested, this, &MainWindow::sendToAgent);
        connect(panel, &PullRequestsPanel::reviewRequested, this, [this](const QList<ReviewComment>& comments) {
            comments_->addFromPullRequest(comments);
            showReview();
        });
        connect(panel, &PullRequestsPanel::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
    }
    if (create) {
        panel->createPullRequest();
    } else {
        showBottomPanel(panel);
    }
}

}  // namespace je
