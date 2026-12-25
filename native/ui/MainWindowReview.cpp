// MainWindow 的審查視窗：開在編輯器區，大小才夠看並排差異。
// The review window of MainWindow. It opens in the editor area, where a side-by-side diff has enough room.
#include "ui/MainWindow.h"

#include "core/Checkpoints.h"
#include "core/GitRepository.h"
#include "ui/CodeEditor.h"
#include "ui/GitIntegration.h"
#include "ui/ReviewPanel.h"
#include "ui/ToolWindows.h"

#include <QAction>
#include <QDir>
#include <QMenu>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextDocument>

namespace je {

namespace {

constexpr int kMessageMs = 6000;

}  // namespace

void MainWindow::addReviewActions(QMenu* git) {
    QAction* first = git->actions().value(0);
    QAction* action = addAction(git, tr("Review Changes"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_K), [this] { showReview(); });
    git->removeAction(action);
    git->insertAction(first, action);
    toolWindows_->link(QStringLiteral("review"), action, tr("Review"));
}

QString MainWindow::reviewedPath(const QString& path) const {
    const GitRepository* repository = git_->repository();
    return repository->isValid() ? repository->absolutePath(path) : QDir::cleanPath(QDir(projectRoot_).filePath(path));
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
    review_ = new ReviewPanel(checkpoints_, std::move(hooks), bottomTabs_);
    toolWindows_->addPanel(QStringLiteral("review"), review_, tr("Review"));
    connect(review_, &ReviewPanel::message, this, [this](const QString& text) { statusBar()->showMessage(text, kMessageMs); });
    return review_;
}

void MainWindow::showReview() {
    ReviewPanel* panel = reviewPanel();
    // 視窗還沒畫出來就先讀，啟動時能早一點看到差異 / Reading starts before the window is drawn, which shows the differences sooner.
    if (!panel->isLoading()) {
        panel->refresh();
    }
    if (tabs_->indexOf(panel) < 0) {
        liftToolTab(panel);
    }
    tabs_->setCurrentWidget(panel);
    panel->setFocus(Qt::ShortcutFocusReason);
}

}  // namespace je
