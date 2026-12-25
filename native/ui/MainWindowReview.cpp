// MainWindow 的審查視窗：開在編輯器區，大小才夠看並排差異。
// The review window of MainWindow. It opens in the editor area, where a side-by-side diff has enough room.
#include "ui/MainWindow.h"

#include "core/Checkpoints.h"
#include "core/GitRepository.h"
#include "core/McpProtocol.h"
#include "core/Review.h"
#include "core/ReviewComments.h"
#include "ui/CodeEditor.h"
#include "ui/GitIntegration.h"
#include "ui/ReviewPanel.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"
#include "ui/ToolWindows.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextDocument>

namespace je {

namespace {

constexpr int kMessageMs = 6000;
constexpr int kMaxNoteChars = 2000;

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
    hooks.sendToTerminal = [this](const QString& text) {
        TerminalWidget* terminal = terminal_->currentTerminal();
        return terminal != nullptr && terminal->offerText(text);
    };
    review_ = new ReviewPanel(checkpoints_, comments_, std::move(hooks), bottomTabs_);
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
        QList<ReviewComment> open;
        for (const ReviewComment& comment : comments_->comments()) {
            if (!comment.handled) {
                open.append(comment);
            }
        }
        auto answer = std::make_shared<QJsonArray>();
        checkpoints_->run(this, [open, answer](const CheckpointStore& store, const QString&) {
            for (const ReviewComment& comment : open) {
                QFile file(QDir(store.git.root).filePath(comment.path));
                const QStringList lines = file.open(QIODevice::ReadOnly) ? reviewText(file.readAll()).split(u'\n') : QStringList();
                const std::optional<int> line = locateComment(comment, lines);
                QJsonObject entry{{"id", comment.id}, {"path", comment.path}, {"line", line.value_or(comment.line)}, {"comment", comment.text}};
                entry.insert(comment.deletedLine ? QStringLiteral("deleted_code") : QStringLiteral("code"), comment.code);
                if (!line) {
                    entry.insert(QStringLiteral("changed_since"), true);
                }
                answer->append(entry);
            }
        }, [answer, reply] {
            reply(mcpTextResult(answer->isEmpty() ? QStringLiteral("There are no open review comments.")
                                                  : QString::fromUtf8(QJsonDocument(*answer).toJson(QJsonDocument::Indented))));
        });
    });
}

void MainWindow::resolveReviewComment(const QJsonObject& arguments, std::function<void(const QJsonObject&)> reply) {
    comments_->whenLoaded(this, [this, id = arguments.value("id").toInt(), note = arguments.value("note").toString().trimmed().left(kMaxNoteChars), reply = std::move(reply)] {
        const ReviewComment* comment = comments_->find(id);
        if (comment == nullptr || note.isEmpty()) {
            reply(mcpTextResult(comment == nullptr ? QStringLiteral("There is no review comment with this id.") : QStringLiteral("The note is empty."), true));
            return;
        }
        comments_->setHandled(id, true, note);
        reply(mcpTextResult(QStringLiteral("Reported to the user. Open comments left: %1").arg(comments_->openCount())));
    });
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
