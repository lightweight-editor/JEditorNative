// MainWindow 的本機整行補全：從專案的 Python 檔學出 n-gram 模型（工作執行緒），離線補完目前這一行。
// The local full-line completion part of MainWindow: learns an n-gram model from the project's Python files on a
// worker and completes the current line offline.

#include "ui/MainWindow.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/LineModel.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"

#include <QDir>
#include <QFutureWatcher>
#include <QStatusBar>
#include <QTextCursor>
#include <QtConcurrentRun>

#include <atomic>
#include <memory>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
// 專案會變：模型用超過這麼久就在背景重學，這次先用舊的 / Projects change: past this age the model relearns in the
// background, and the old one serves meanwhile.
constexpr qint64 kModelLifetimeMs = 10 * 60 * 1000;
constexpr int kMaxTrainingFiles = 5000;

}  // namespace

void MainWindow::completeLineLocally() {
    CodeEditor* editor = currentEditor();
    if (!editor || editor->isReadOnly() || projectRoot_.isEmpty()) {
        return;
    }
    const bool current = lineModel_ && lineModelRoot_ == projectRoot_;
    if (!current || lineModelAge_.elapsed() > kModelLifetimeMs) {
        trainLineModel(current ? std::function<void()>() : [this] { completeLineLocally(); });
        if (!current) {
            return;
        }
    }
    QTextCursor cursor = editor->textCursor();
    if (cursor.hasSelection()) {
        cursor.setPosition(cursor.selectionStart());
    }
    const QString suggestion = lineModel_->complete(editor->mirror()->text().left(cursor.position()));
    if (suggestion.isEmpty()) {
        statusBar()->showMessage(tr("No confident completion here"), kStatusMs);
        return;
    }
    // 插入後選取：繼續打字就取代，Ctrl+Z 移除 / Inserted and selected: typing replaces it, Ctrl+Z removes it.
    const int start = cursor.position();
    cursor.insertText(suggestion);
    cursor.setPosition(start);
    cursor.setPosition(start + static_cast<int>(suggestion.size()), QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
}

void MainWindow::trainLineModel(std::function<void()> then) {
    if (lineModelTraining_ || !fileIndex_ || !fileIndex_->isReady()) {
        statusBar()->showMessage(tr("Learning from the project… try again in a moment"), kStatusMs);
        return;
    }
    QStringList files;
    const QDir root(projectRoot_);
    for (const QString& relative : fileIndex_->files()) {
        if (relative.endsWith(QLatin1String(".py")) && files.size() < kMaxTrainingFiles) {
            files.append(root.filePath(relative));
        }
    }
    lineModelTraining_ = true;
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<LineModel>(this);
    BackgroundTasks::instance().watch(watcher, tr("Learning completions from the project…"), [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel, project = projectRoot_, then = std::move(then)] {
        watcher->deleteLater();
        lineModelTraining_ = false;
        if (cancel->load() || project != projectRoot_) {
            return;
        }
        lineModel_ = std::make_shared<const LineModel>(watcher->result());
        lineModelRoot_ = project;
        lineModelAge_.start();
        if (then) {
            then();
        }
    });
    watcher->setFuture(QtConcurrent::run([files, cancel] { return LineModel::train(files, *cancel); }));
}

}  // namespace je
