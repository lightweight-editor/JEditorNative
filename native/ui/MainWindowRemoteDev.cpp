// MainWindow 的遠端開發：把 SSH 主機上的專案鏡像到本機開啟，儲存時自動上傳，並提供遠端終端機與同步。
// The remote development part of MainWindow: mirror a project on an SSH host locally and open it, upload on save,
// and offer a remote terminal and synchronisation.

#include "ui/MainWindow.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/LspTypes.h"
#include "core/RemoteJobs.h"
#include "core/RemoteMirror.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"
#include "ui/DeploymentQueue.h"
#include "ui/DevContainerSession.h"
#include "ui/LspManager.h"
#include "ui/TerminalPanel.h"

#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QSpinBox>
#include <QStatusBar>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <atomic>
#include <memory>
#include <optional>

namespace je {

namespace {

constexpr int kStatusMs = 8000;
constexpr int kShownConflicts = 20;
constexpr qsizetype kMirrorIdChars = 12;
constexpr char kRemoteName[] = "Remote";
constexpr char kLastKey[] = "remoteDevelopment/last";

QString remoteFolder() {
    return QDir::cleanPath(QDir(configDirectory()).filePath(QStringLiteral("remote")));
}

// 每個主機與資料夾各有一個鏡像目錄，名稱取遠端資料夾的最後一段
// Each host and folder has its own mirror, named after the remote folder's last part.
QString mirrorFor(const RemoteHost& host) {
    const QByteArray key = QStringLiteral("%1:%2:%3").arg(host.address).arg(host.port).arg(host.root).toUtf8();
    const QString id = QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(kMirrorIdChars));
    const QString name = host.root.section(u'/', -1);
    return remoteFolder() + u'/' + id + u'/' + (name.isEmpty() ? QStringLiteral("project") : name);
}

constexpr char kServerLookupName[] = "remoteServerLookup";

// 遠端語言伺服器指令的查詢結果 / The result of looking up the remote language-server command.
struct ServerLookup {
    QStringList command;
    QProcessEnvironment environment;
    QString error;
};

// 查 ssh 只碰檔案系統，一條執行緒就夠；永不解構（見 core/WorkerPools）
// Looking up ssh only touches the file system, so one thread is enough; never destroyed (see core/WorkerPools).
QThreadPool* remoteLookupPool() {
    static QThreadPool* const pool = createWorkerPool(1);
    return pool;
}

// 單引號包住遠端路徑給遠端殼層 / Single-quote the remote path for the remote shell.
QString shellQuoted(const QString& text) {
    QString quoted = text;
    quoted.replace(u'\'', QStringLiteral("'\\''"));
    return u'\'' + quoted + u'\'';
}

}  // namespace

void MainWindow::addRemoteDevelopmentActions(QMenu* tools) {
    QMenu* menu = tools->addMenu(tr("Remote Development"));
    addAction(menu, tr("Open Remote Project…"), QKeySequence(), [this] { openRemoteProject(); });
    addAction(menu, tr("Synchronize from Remote"), QKeySequence(), [this] {
        if (const auto host = remoteProjectHost(); host && !host->shared) {
            synchronizeMirror(*host, {});
        } else {
            statusBar()->showMessage(tr("Open a remote project first"), kStatusMs);
        }
    });
    addAction(menu, tr("Open Remote Terminal"), QKeySequence(), [this] { openRemoteTerminal(); });
}

std::optional<RemoteHost> MainWindow::askRemoteProject() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Open Remote Project"));
    auto* form = new QFormLayout(&dialog);
    const QStringList last = openSettings()->value(QLatin1StringView(kLastKey)).toStringList();
    auto* destination = new QLineEdit(last.value(0), &dialog);
    destination->setPlaceholderText(QStringLiteral("user@host"));
    auto* port = new QSpinBox(&dialog);
    port->setRange(1, RemoteHost::kMaxPort);
    port->setValue(last.value(1).toInt() > 0 ? last.value(1).toInt() : RemoteHost::kDefaultPort);
    auto* folder = new QLineEdit(last.value(2), &dialog);
    folder->setPlaceholderText(QStringLiteral("/home/user/project"));
    auto* python = new QLineEdit(last.value(3, QStringLiteral("python3")), &dialog);
    form->addRow(tr("SSH destination:"), destination);
    form->addRow(tr("Port:"), port);
    form->addRow(tr("Remote folder:"), folder);
    form->addRow(tr("Remote Python:"), python);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return {};
    }
    RemoteHost host;
    host.name = QLatin1StringView(kRemoteName);
    host.address = destination->text().trimmed();
    host.port = port->value();
    host.root = QDir::cleanPath(folder->text().trimmed());
    host.python = python->text().trimmed();
    host.project = mirrorFor(host);
    if (!host.valid()) {
        QMessageBox::warning(this, tr("Open Remote Project"),
                             tr("Check the SSH destination (user@host), the absolute remote folder without hidden parts, and the Python command."));
        return {};
    }
    openSettings()->setValue(QLatin1StringView(kLastKey), QStringList{host.address, QString::number(host.port), host.root, host.python});
    return host;
}

void MainWindow::openRemoteProject() {
    auto host = askRemoteProject();
    if (!host) {
        return;
    }
    if (!QDir().mkpath(host->project)) {
        QMessageBox::warning(this, tr("Open Remote Project"), tr("Could not create %1").arg(host->project));
        return;
    }
    host->project = QDir::cleanPath(QFileInfo(host->project).canonicalFilePath());
    // 鏡像就是一般專案：遠端主機設定讓 Remote Hosts、Deployment 與遠端執行直接可用，儲存時自動上傳
    // The mirror is an ordinary project. Its host profile makes Remote Hosts, Deployment and remote runs work, and
    // saving uploads automatically.
    saveRemoteHosts(host->project, {*host});
    enableDeployment(host->project, host->name);
    synchronizeMirror(*host, [this, project = host->project] { openProject(project); });
}

std::optional<RemoteHost> MainWindow::remoteProjectHost() const {
    if (const auto& container = devContainer_->host(); container && container->project == projectRoot_) {
        return container;
    }
    if (projectRoot_.isEmpty() || !pathKey(projectRoot_).startsWith(pathKey(remoteFolder()) + u'/')) {
        return {};
    }
    for (const RemoteHost& host : remoteHosts(projectRoot_)) {
        if (host.name == QLatin1StringView(kRemoteName) && host.kind == RemoteHost::Kind::Ssh) {
            return host;
        }
    }
    return {};
}

void MainWindow::synchronizeMirror(const RemoteHost& host, std::function<void()> then) {
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<MirrorOutcome>(this);
    BackgroundTasks::instance().watch(watcher, tr("Synchronizing %1…").arg(host.address), [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel, host, then = std::move(then)] {
        watcher->deleteLater();
        const MirrorOutcome outcome = watcher->result();
        DeploymentQueue::forget(host, outcome.downloaded);
        if (cancel->load()) {
            return;
        }
        if (!outcome.error.isEmpty()) {
            QMessageBox::warning(this, tr("Remote Development"), outcome.error);
            return;
        }
        reportMirrorOutcome(outcome);
        if (fileIndex_) {
            fileIndex_->refresh();
        }
        if (then) {
            then();
        }
    });
    watcher->setFuture(QtConcurrent::run([host, cancel] { return syncRemoteMirror(host, mirrorManifestPath(host.project), *cancel); }));
}

void MainWindow::reportMirrorOutcome(const MirrorOutcome& outcome) {
    statusBar()->showMessage(tr("Synchronized: %1 downloaded, %2 removed, %3 failed").arg(outcome.written).arg(outcome.removed).arg(outcome.failed),
                             kStatusMs);
    QStringList notes;
    if (outcome.truncated) {
        notes.append(tr("The remote project has more files than the mirror holds; only the first part was synchronized."));
    }
    if (!outcome.conflicts.isEmpty()) {
        notes.append(tr("These files changed both here and on the remote, so the local version was kept:\n%1")
                         .arg(outcome.conflicts.mid(0, kShownConflicts).join(u'\n')));
    }
    if (!notes.isEmpty()) {
        QMessageBox::information(this, tr("Remote Development"), notes.join(QStringLiteral("\n\n")));
    }
}

// 遠端專案的 Python 分析在遠端進行，才看得到遠端安裝的套件。找 ssh 要檢查 PATH 的每個目錄，所以在工作執行緒做；
// 新的查詢取代舊的，專案換掉時結果作廢。
// A remote project's Python analysis runs on the remote, so it sees the packages installed there. Finding ssh checks
// every PATH entry, so it runs on a worker; a new lookup replaces the old one, and a result for another project is dropped.
void MainWindow::useRemoteLanguageServer() {
    delete findChild<QFutureWatcherBase*>(QLatin1StringView(kServerLookupName), Qt::FindDirectChildrenOnly);
    const auto host = remoteProjectHost();
    // 容器裡沒有語言伺服器時沿用這台電腦的 / Without a language server in the container, this computer's keeps working.
    if (!host || (host->shared && !devContainer_->hasLanguageServer())) {
        lsp_->setRemotePythonServer({});
        return;
    }
    auto* watcher = new QFutureWatcher<ServerLookup>(this);
    watcher->setObjectName(QLatin1StringView(kServerLookupName));
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root = projectRoot_] {
        watcher->setObjectName(QString());
        watcher->deleteLater();
        if (root != projectRoot_) {
            return;
        }
        const ServerLookup lookup = watcher->result();
        if (!lookup.error.isEmpty()) {
            statusBar()->showMessage(lookup.error, kStatusMs);
        }
        lsp_->setRemotePythonServer(lookup.command, lookup.environment);
    });
    watcher->setFuture(QtConcurrent::run(remoteLookupPool(), [host = *host] {
        ServerLookup lookup;
        lookup.command = remoteLanguageServerCommand(host, &lookup.error, &lookup.environment);
        return lookup;
    }));
}

void MainWindow::openRemoteTerminal() {
    const auto host = remoteProjectHost();
    if (host && host->shared) {
        openContainerTerminal();
        return;
    }
    if (!host) {
        statusBar()->showMessage(tr("Open a remote project first"), kStatusMs);
        return;
    }
    // ssh 在工作執行緒找；視窗是情境物件，關掉後不會收到結果，換了專案的結果也不用
    // ssh is found on a worker. The window is the context object, so a closed window never receives the result, and a
    // result for a project no longer open is dropped.
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, host = *host, root = projectRoot_] {
        watcher->deleteLater();
        const QString ssh = watcher->result();
        if (root != projectRoot_) {
            return;
        }
        if (ssh.isEmpty()) {
            statusBar()->showMessage(tr("Install the OpenSSH client on PATH outside the project"), kStatusMs);
            return;
        }
        // 互動式的連線：第一次連線時可以在這裡確認主機金鑰，之後同步與上傳才能在背景進行
        // An interactive connection: the host key can be confirmed here the first time, which background sync and upload need.
        const QString remote = QStringLiteral("cd %1 && exec \"${SHELL:-/bin/sh}\" -l").arg(shellQuoted(host.root));
        showBottomPanel(terminal_);
        terminal_->openCommand({ssh, QStringLiteral("-t"), QStringLiteral("-p"), QString::number(host.port), QStringLiteral("--"),
                                host.address, remote},
                               projectRoot_, QProcessEnvironment::systemEnvironment(), tr("Remote: %1").arg(host.address));
    });
    watcher->setFuture(QtConcurrent::run(remoteLookupPool(), [root = projectRoot_] {
        return trustedClient(QStringLiteral("ssh"), QProcessEnvironment::systemEnvironment(), root);
    }));
}

}  // namespace je
