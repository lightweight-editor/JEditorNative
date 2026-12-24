// MainWindow 的 Deployment：把專案檔案上傳到 Remote Interpreters 設定的主機。
// The Deployment part of MainWindow: upload project files to a host from Remote Interpreters.

#include "ui/MainWindow.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/RemoteMirror.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/DeploymentQueue.h"
#include "ui/QuickOpenDialog.h"
#include "ui/UploadPassword.h"

#include <QFutureWatcher>
#include <QMenu>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QtConcurrentRun>

#include <atomic>
#include <memory>
#include <optional>

namespace je {

namespace {

constexpr int kStatusMs = 8000;
constexpr char kHostKey[] = "deploymentHost";
constexpr char kAutomaticKey[] = "deploymentAutoUpload";

QString deploymentKey(const QString& root, const char* name) {
    return projectGroup(root) + u'/' + QLatin1StringView(name);
}

std::optional<RemoteHost> storedHost(const QString& root) {
    const QString name = openSettings()->value(deploymentKey(root, kHostKey)).toString();
    for (const RemoteHost& host : deploymentHosts(root)) {
        if (host.name == name && host.valid()) {
            return host;
        }
    }
    return {};
}

}  // namespace

void MainWindow::addDeploymentActions(QMenu* tools) {
    deployment_ = new DeploymentQueue(this);
    QMenu* menu = tools->addMenu(tr("Deployment"));
    addAction(menu, tr("Upload Changed Files…"), QKeySequence(), [this] { deployChangedFiles(); });
    addAction(menu, tr("Upload Current File"), QKeySequence(), [this] { deployCurrentFile(); });
    QAction* automatic = addAction(menu, tr("Automatic Upload on Save"), QKeySequence(), [] {});
    automatic->setCheckable(true);
    connect(automatic, &QAction::toggled, this, [this](bool enabled) {
        if (!projectRoot_.isEmpty()) {
            openSettings()->setValue(deploymentKey(projectRoot_, kAutomaticKey), enabled);
        }
    });
    connect(menu, &QMenu::aboutToShow, this, [this, automatic] {
        const QSignalBlocker blocker(automatic);
        // 每次都要問密碼的主機不能自動上傳 / A host that asks for its password every time cannot upload by itself.
        const auto host = projectRoot_.isEmpty() ? std::nullopt : storedHost(projectRoot_);
        automatic->setEnabled(!projectRoot_.isEmpty() && !(host && host->needsPassword()));
        automatic->setChecked(!projectRoot_.isEmpty() && openSettings()->value(deploymentKey(projectRoot_, kAutomaticKey)).toBool());
    });
    addAction(menu, tr("Choose Deployment Host…"), QKeySequence(), [this] { withDeploymentHost({}, true); });
    connect(deployment_, &DeploymentQueue::finished, this, [this](int uploaded, int failed, const QString& error) {
        const QString done = tr("Uploaded %n file(s)", nullptr, uploaded);
        statusBar()->showMessage(failed == 0 ? done : done + QStringLiteral(" · ") + tr("%n failed: %1", nullptr, failed).arg(error),
                                 kStatusMs);
    });
}

// 記住的主機優先；只有一台時直接使用；否則讓使用者選並記住
// The remembered host first; a single host is used directly; otherwise the user picks one, which is remembered.
void MainWindow::withDeploymentHost(std::function<void(const RemoteHost&)> next, bool choose) {
    const QList<RemoteHost> hosts = projectRoot_.isEmpty() ? QList<RemoteHost>() : deploymentHosts(projectRoot_);
    if (hosts.isEmpty()) {
        statusBar()->showMessage(tr("Add a host in Settings › Remote Interpreters first"), kStatusMs);
        return;
    }
    const auto remembered = choose ? std::nullopt : storedHost(projectRoot_);
    if (remembered || (!choose && hosts.size() == 1)) {
        const RemoteHost host = remembered ? *remembered : hosts.first();
        openSettings()->setValue(deploymentKey(projectRoot_, kHostKey), host.name);
        if (next) {
            next(host);
        }
        return;
    }
    auto* dialog = new QuickOpenDialog(this, tr("Deployment host"));
    QList<QuickItem> items;
    for (const RemoteHost& host : hosts) {
        items.append({host.name, host.destination() + u':' + host.root, host.name});
    }
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this, hosts, next, root = projectRoot_](const QVariant& value) {
        for (const RemoteHost& host : hosts) {
            if (host.name == value.toString() && root == projectRoot_) {
                openSettings()->setValue(deploymentKey(root, kHostKey), host.name);
                statusBar()->showMessage(tr("Deployment host: %1").arg(host.name), kStatusMs);
                if (next) {
                    next(host);
                }
            }
        }
    });
    dialog->popup();
}

// 在工作執行緒比對檔案資訊，confirm 時先問再上傳 / Compare file metadata on a worker, asking first when confirm is set.
void MainWindow::planDeployment(const RemoteHost& host, const QStringList& files, bool onlyChanged, bool confirm) {
    auto* watcher = new QFutureWatcher<DeploymentPlan>(this);
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    BackgroundTasks::instance().watch(watcher, tr("Checking files to upload…"), [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, host, confirm, cancel] {
        watcher->deleteLater();
        const DeploymentPlan plan = watcher->result();
        if (cancel->load() || host.project != projectRoot_) {
            return;
        }
        if (plan.files.isEmpty()) {
            statusBar()->showMessage(tr("Nothing to upload to %1 (%n file(s) skipped)", nullptr, plan.skipped).arg(host.name), kStatusMs);
            return;
        }
        if (!confirm) {
            startUpload(host, plan);
            return;
        }
        const QString limit = plan.limited ? u' ' + tr("The first %1 are uploaded now.").arg(kMaxDeploymentFiles) : QString();
        auto* box = new QMessageBox(QMessageBox::Question, tr("Upload Changed Files"),
                                    tr("Upload %n changed file(s) to %1 and replace the remote copies?", nullptr,
                                       static_cast<int>(plan.files.size()))
                                            .arg(host.destination() + u':' + host.root) + limit,
                                    QMessageBox::Yes | QMessageBox::No, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        connect(box, &QMessageBox::finished, this, [this, host, plan](int result) {
            if (result == QMessageBox::Yes && host.project == projectRoot_) {
                startUpload(host, plan);
            }
        });
        box->open();
    });
    const auto record = onlyChanged ? DeploymentQueue::record(host) : QHash<QString, QString>();
    // 遠端開發的鏡像：剛同步下來的檔案遠端已經有了 / A remote development mirror: the remote already has the files that
    // were synchronised from it.
    const auto remote = remoteProjectHost();
    const QString manifest = onlyChanged && remote && *remote == host ? mirrorManifestPath(host.project) : QString();
    watcher->setFuture(QtConcurrent::run([host, files, record, cancel, manifest] {
        return je::planDeployment(host, files, record, *cancel, manifest.isEmpty() ? MirrorManifest() : loadMirrorManifest(manifest));
    }));
}

void MainWindow::startUpload(const RemoteHost& host, const DeploymentPlan& plan) {
    if (!host.needsPassword()) {
        deployment_->upload(host, plan);
        return;
    }
    askUploadPassword(this, host, [this, host, plan](const QString& password) {
        if (host.project == projectRoot_) {
            deployment_->upload(host, plan, password);
        }
    });
}

// 遠端專案執行前，把改過的檔案都送到主機並等它們完成，跑的才會是眼前的程式。
// Before a remote project runs, send every changed file to the host and wait, so that what runs is what is on screen.
void MainWindow::uploadForRemoteRun(const RemoteHost& host, std::function<void(bool)> then) {
    if (host.shared) {
        then(true);
        return;
    }
    if (!openSettings()->value(deploymentKey(host.project, kAutomaticKey)).toBool()) {
        statusBar()->showMessage(tr("Automatic upload is off, so %1 runs the copies it already has").arg(host.address), kStatusMs);
        then(true);
        return;
    }
    QStringList known = fileIndex_->isReady() ? fileIndex_->files() : QStringList();
    for (const CodeEditor* editor : editors()) {
        if (const QString relative = host.relativeFile(editor->filePath()); !relative.isEmpty()) {
            known.append(relative);
        }
    }
    auto* watcher = new QFutureWatcher<DeploymentPlan>(this);
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    BackgroundTasks::instance().watch(watcher, tr("Checking files to upload…"), [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, host, cancel, then = std::move(then)] {
        watcher->deleteLater();
        const DeploymentPlan plan = watcher->result();
        if (cancel->load() || host.project != projectRoot_) {
            then(false);
        } else if (plan.files.isEmpty()) {
            then(true);
        } else {
            uploadThen(host, plan, then);
        }
    });
    watcher->setFuture(QtConcurrent::run([host, known, record = DeploymentQueue::record(host), cancel] {
        return planRemoteRun(host, known, record, *cancel);
    }));
}

void MainWindow::saveAndUpload(const RemoteHost& host, const std::function<void(bool)>& then) {
    if (saveAll([this, host, then] { saveAndUpload(host, then); })) {
        uploadForRemoteRun(host, then);
    }
}

void MainWindow::uploadThen(const RemoteHost& host, const DeploymentPlan& plan, const std::function<void(bool)>& then) {
    connect(deployment_, &DeploymentQueue::finished, this,
            [this, host, then, more = plan.limited](int, int failed, const QString& error) {
        if (host.project != projectRoot_) {
            then(false);
        } else if (failed > 0 || !error.isEmpty()) {
            // 等 finished 的另一個接收者先寫完狀態列，這裡的說明才留得住 / Queued, so this message outlives the one the
            // other receiver of finished writes.
            QMetaObject::invokeMethod(this, [this, error] {
                statusBar()->showMessage(tr("Not started, because uploading to the remote host failed: %1").arg(error), kStatusMs);
            }, Qt::QueuedConnection);
            then(false);
        } else if (more) {
            uploadForRemoteRun(host, then);
        } else {
            then(true);
        }
    }, Qt::SingleShotConnection);
    deployment_->upload(host, plan);
}

void MainWindow::deployChangedFiles() {
    if (!fileIndex_->isReady() || fileIndex_->root() != projectRoot_) {
        statusBar()->showMessage(tr("Wait for the project index, then upload again"), kStatusMs);
        return;
    }
    withDeploymentHost([this](const RemoteHost& host) { planDeployment(host, fileIndex_->files(), true, true); });
}

void MainWindow::deployCurrentFile() {
    CodeEditor* editor = currentEditor();
    if (!editor || editor->filePath().isEmpty() || editor->document()->isModified()) {
        statusBar()->showMessage(tr("Save a project file before uploading it"), kStatusMs);
        return;
    }
    withDeploymentHost([this, path = editor->filePath()](const RemoteHost& host) {
        const QString relative = host.relativeFile(path);
        if (relative.isEmpty()) {
            statusBar()->showMessage(tr("This file is outside the project or cannot be uploaded"), kStatusMs);
            return;
        }
        planDeployment(host, {relative}, false, false);
    });
}

void MainWindow::enableDeployment(const QString& root, const QString& hostName) {
    auto settings = openSettings();
    settings->setValue(deploymentKey(root, kHostKey), hostName);
    settings->setValue(deploymentKey(root, kAutomaticKey), true);
}

// 只有使用者開啟自動上傳且已選好主機時才會動作 / Acts only after the user enabled automatic upload and chose a host.
void MainWindow::uploadOnSave(const QString& path) {
    if (projectRoot_.isEmpty() || !openSettings()->value(deploymentKey(projectRoot_, kAutomaticKey)).toBool()) {
        return;
    }
    const auto host = storedHost(projectRoot_);
    const QString relative = host ? host->relativeFile(path) : QString();
    if (!relative.isEmpty() && host->needsPassword()) {
        statusBar()->showMessage(tr("Not uploaded: %1 asks for its password every time. Use Upload Changed Files.").arg(host->name), kStatusMs);
    } else if (!relative.isEmpty()) {
        planDeployment(*host, {relative}, true, false);
    }
}

}  // namespace je
