// MainWindow 的 Dev Container：在專案自己的容器裡執行、測試、偵錯與分析。
// The Dev Container part of MainWindow: run, test, debug and analyse inside the project's own container.

#include "ui/MainWindow.h"

#include "core/WorkerPools.h"
#include "ui/DevContainerSession.h"
#include "ui/RemoteInstall.h"
#include "ui/RunPanel.h"
#include "ui/TerminalPanel.h"

#include <QFutureWatcher>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QStatusBar>
#include <QThreadPool>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kStatusMs = 8000;
constexpr char kLabelName[] = "DevContainerLabel";

QThreadPool* searchPool() {
    static QThreadPool* const pool = createWorkerPool(1);
    return pool;
}

}  // namespace

void MainWindow::addDevContainerActions(QMenu* tools) {
    QMenu* menu = tools->addMenu(tr("Dev Container"));
    const auto open = [this](bool rebuild) {
        if (projectRoot_.isEmpty()) {
            statusBar()->showMessage(tr("Open a project first"), kStatusMs);
        } else if (saveAll([this, rebuild] { devContainer_->open(projectRoot_, rebuild); })) {
            devContainer_->open(projectRoot_, rebuild);
        }
    };
    addAction(menu, tr("Open in Dev Container…"), QKeySequence(), [open] { open(false); });
    addAction(menu, tr("Rebuild Dev Container…"), QKeySequence(), [open] { open(true); });
    QAction* terminal = addAction(menu, tr("Dev Container Terminal"), QKeySequence(), [this] { openContainerTerminal(); });
    QAction* leave = addAction(menu, tr("Return to This Computer"), QKeySequence(), [this] {
        if (confirmStopProjectProcesses()) {
            for (const QString& title : run_->runningTitles()) {
                run_->stopTitled(title);
            }
            devContainer_->close();
        }
    });
    auto* label = new QLabel(this);
    label->setObjectName(QLatin1StringView(kLabelName));
    label->hide();
    statusBar()->addPermanentWidget(label);
    const auto update = [this, terminal, leave, label] {
        const bool inside = devContainer_->host().has_value();
        terminal->setEnabled(inside);
        leave->setEnabled(inside);
        label->setText(tr("Dev Container: %1").arg(devContainer_->name()));
        label->setVisible(inside);
    };
    update();
    connect(devContainer_, &DevContainerSession::changed, this, update);
    connect(devContainer_, &DevContainerSession::changed, this, &MainWindow::onDevContainerChanged);
    connect(devContainer_, &DevContainerSession::message, this, [this](const QString& text) {
        statusBar()->showMessage(text, kStatusMs);
        if (devContainer_->isOpening()) {
            showBottomPanel(run_);
        }
    });
}

void MainWindow::onDevContainerChanged() {
    useRemoteLanguageServer();
    if (devContainer_->host() && !devContainer_->hasLanguageServer()) {
        offerContainerLanguageServer();
    }
}

// 沒有它，補全與錯誤只看得到這台電腦的套件，不是容器裡的 / Without it completion and errors know this computer's packages
// only, not the container's.
void MainWindow::offerContainerLanguageServer() {
    auto* box = new QMessageBox(QMessageBox::Question, tr("Dev Container"),
                                tr("The container has no Python language server, so completion uses the packages of this computer. "
                                   "Install basedpyright in the container?"),
                                QMessageBox::Yes | QMessageBox::No, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::finished, this, [this](int result) {
        const auto host = devContainer_->host();
        if (result != QMessageBox::Yes || !host) {
            return;
        }
        installRemotePackage(this, tr("Dev Container"), *host, QStringLiteral("basedpyright"), [this, host = *host] {
            if (devContainer_->host() == host) {
                devContainer_->setHasLanguageServer(true);
                useRemoteLanguageServer();
            }
        });
    });
    box->open();
}

void MainWindow::openContainerTerminal() {
    QProcessEnvironment environment;
    const QStringList command = devContainer_->terminalCommand(environment);
    if (command.isEmpty()) {
        statusBar()->showMessage(tr("Open the project in its Dev Container first"), kStatusMs);
        return;
    }
    showBottomPanel(terminal_);
    terminal_->openCommand(command, projectRoot_, environment, tr("Dev Container"));
}

void MainWindow::announceDevContainer() {
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root = projectRoot_] {
        watcher->deleteLater();
        if (watcher->result() && root == projectRoot_ && !devContainer_->host() && !devContainer_->isOpening()) {
            statusBar()->showMessage(tr("This project has a Dev Container. Open it with Tools › Dev Container."), kStatusMs);
        }
    });
    watcher->setFuture(QtConcurrent::run(searchPool(), [root = projectRoot_] { return !findDevContainers(root).isEmpty(); }));
}

}  // namespace je
