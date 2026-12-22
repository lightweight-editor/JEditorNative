#include "ui/MainWindow.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "ui/CodeEditor.h"
#include "ui/RemoteHostsPanel.h"
#include "ui/RemoteInterpretersPage.h"
#include "ui/RunPanel.h"
#include "ui/ToolWindows.h"

#include <QFileInfo>
#include <QFutureWatcher>
#include <QPointer>
#include <QTabWidget>
#include <QtConcurrentRun>

namespace je {

namespace {

void openRemoteLocation(MainWindow* window, FileIndex* index, const RemoteHost& host, const QString& path, LspPosition position) {
    if (index->root() != host.project || position.line < 0) {
        return;
    }
    // 遠端輸出不可信。只導覽到原專案內已映射且不是連結的檔案。
    // Treat remote output as untrusted. Follow only mapped files without links in the original project.
    const auto relative = host.relativeFile(host.localPath(path));
    if (relative.isEmpty()) {
        return;
    }
    auto* watcher = new QFutureWatcher<QString>(window);
    BackgroundTasks::instance().watch(watcher, MainWindow::tr("Checking mapped file…"), [watcher] { watcher->cancel(); });
    QObject::connect(watcher, &QFutureWatcher<QString>::finished, window, [window, watcher, position, host, index] {
        watcher->deleteLater();
        if (!watcher->isCanceled() && index->root() == host.project && !watcher->result().isEmpty()) {
            window->openLocation(watcher->result(), position);
        }
    });
    watcher->setFuture(QtConcurrent::run([relative, host] {
        const auto local = host.checkedFile(relative);
        return !local.isEmpty() && QFileInfo(local).isFile() ? local : QString();
    }));
}

}  // namespace

void MainWindow::showRemoteHosts() {
    auto* panel = findChild<RemoteHostsPanel*>();
    if (!panel) {
        RemoteHostsPanel::Hooks hooks;
        hooks.currentFile = [this] {
            auto* editor = currentEditor();
            return editor ? editor->filePath() : QString();
        };
        hooks.modified = [this](const QString& path) {
            auto* editor = editorForPath(path);
            return editor && editor->document()->isModified();
        };
        hooks.isOpen = [this](const QString& path) { return editorForPath(path) != nullptr; };
        panel = new RemoteHostsPanel(std::move(hooks), bottomTabs_);
        toolWindows_->addPanel(QStringLiteral("remoteHosts"), panel, tr("Remote Hosts"));
        connect(panel, &RemoteHostsPanel::configureRequested, this, [this] {
            showSettings(RemoteInterpretersPage::tr("Remote Interpreters"));
        });
        connect(fileIndex_, &FileIndex::projectChanged, panel, [this, panel] { panel->refreshProfiles(projectRoot_); });
        connect(panel, &RemoteHostsPanel::downloaded, fileIndex_, &FileIndex::refresh);
        connect(panel, &RemoteHostsPanel::runRequested, this, [this, panel](const RemoteRequest& request, const RunCommand& command) {
            const auto host = request.host;
            const auto path = request.path;
            RunOptions options;
            options.displayCommand = host.destination() + QStringLiteral("   ") + host.python + u' ' + host.root + u'/' + path;
            options.rerun = [this, guard = QPointer<RemoteHostsPanel>(panel), host, path] {
                if (guard) {
                    showBottomPanel(guard);
                    guard->rerun(host, path);
                }
            };
            options.openLocation = [this, host](const QString& file, int line, int column) {
                openRemoteLocation(this, fileIndex_, host, file, {line, column});
            };
            showBottomPanel(run_);
            run_->run(tr("Remote %1 / %2").arg(host.name, path), command, std::move(options));
        });
    }
    panel->refreshProfiles(projectRoot_);
    showBottomPanel(panel);
}

}  // namespace je
