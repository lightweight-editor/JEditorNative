// MainWindow 找不到 Python 時的處理：下載安裝、選直譯器，裝好後為專案建立 .venv。
// What MainWindow does when there is no Python: download and install one or choose an interpreter,
// then offer a .venv for the project.

#include "core/Interpreter.h"
#include "core/ProjectLifecycle.h"
#include "core/PythonInstaller.h"
#include "core/Settings.h"
#include "ui/DownloadPythonDialog.h"
#include "ui/InterpreterPage.h"
#include "ui/LspManager.h"
#include "ui/MainWindow.h"
#include "ui/PythonDiscovery.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScopeGuard>
#include <QStatusBar>
#include <QTimer>
#include <QtConcurrentRun>

#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kDiscoveryWaitMs = 8000;

}  // namespace

void MainWindow::offerPythonSetup(const QString& title) {
    // 已經在等搜尋或正在問時不再疊一個 / Never stack a second request while one waits or asks.
    if (pythonSetupPending_) {
        return;
    }
    PythonDiscovery& discovery = PythonDiscovery::instance();
    discovery.ensureScanned();
    if (!discovery.isScanning()) {
        askPythonSetup(title);
        return;
    }
    // 完整搜尋（uv、py 啟動器）在背景跑，結束或逾時才問，介面不必等；接線的情境物件是視窗的子物件，視窗關掉就一起斷開
    // The full search (uv, the py launcher) runs in the background and the question comes once it ends or
    // times out, so the UI never waits; the connections' context object is a child of the window, so
    // closing the window cuts them.
    pythonSetupPending_ = true;
    const QString searching = tr("Looking for Python…");
    statusBar()->showMessage(searching, kDiscoveryWaitMs);
    auto* waiter = new QObject(this);
    const auto done = std::make_shared<bool>(false);
    const auto finish = [this, waiter, done, title, searching] {
        if (std::exchange(*done, true)) {
            return;
        }
        waiter->deleteLater();
        if (statusBar()->currentMessage() == searching) {
            statusBar()->clearMessage();
        }
        // 排到事件迴圈再問：不在搜尋的訊號裡開對話框 / Ask from the event loop, not inside the search's signal.
        QMetaObject::invokeMethod(this, [this, title] { askPythonSetup(title); }, Qt::QueuedConnection);
    };
    connect(&discovery, &PythonDiscovery::updated, waiter, finish);
    QTimer::singleShot(kDiscoveryWaitMs, waiter, finish);
}

void MainWindow::shareInterpreterWithServers() {
    lsp_->setPythonInterpreterSource([this] { return projectInterpreter(); });
    // 找到新的 Python 或建好 .venv 之後，專案的直譯器可能不同 / A newly found Python or a new .venv may change the project's interpreter.
    connect(&PythonDiscovery::instance(), &PythonDiscovery::updated, lsp_, &LspManager::refreshPythonInterpreter);
}

void MainWindow::askPythonSetup(const QString& title) {
    pythonSetupPending_ = true;
    const auto release = qScopeGuard([this] { pythonSetupPending_ = false; });
    const QStringList found = PythonDiscovery::instance().interpreters();
    // 像 PyCharm：沒有直譯器時直接提供下載，而不是只說找不到
    // As in PyCharm: with no interpreter, offer to download one instead of only saying none was found.
    QMessageBox box(QMessageBox::Question, title,
                    found.isEmpty() ? tr("No Python interpreter was found on this computer.\n\nDownload and install Python, "
                                         "or choose an interpreter yourself?")
                                    : tr("This project has no Python interpreter yet. Python was found at:\n%1")
                                          .arg(QDir::toNativeSeparators(found.first())),
                    QMessageBox::Cancel, this);
    QPushButton* use = found.isEmpty() ? nullptr : box.addButton(tr("Use This Python"), QMessageBox::AcceptRole);
    QPushButton* download = box.addButton(tr("Download Python…"), QMessageBox::AcceptRole);
    QPushButton* choose = box.addButton(tr("Choose Interpreter…"), QMessageBox::AcceptRole);
    box.setDefaultButton(use != nullptr ? use : download);
    box.exec();
    if (use != nullptr && box.clickedButton() == use) {
        openSettings()->setValue(projectKey(projectRoot_, QLatin1StringView(settings_keys::kProjectInterpreter)), found.first());
        statusBar()->showMessage(tr("The project now uses %1; run it again").arg(QDir::toNativeSeparators(found.first())),
                                 kStatusMessageMs);
        lsp_->refreshPythonInterpreter();
    } else if (box.clickedButton() == download) {
        downloadPython();
    } else if (box.clickedButton() == choose) {
        showSettings(InterpreterPage::tr("Python Interpreter"));
    }
}

void MainWindow::downloadPython() {
    DownloadPythonDialog dialog(this);
    dialog.exec();
    const QString python = dialog.installedInterpreter();
    if (python.isEmpty()) {
        return;
    }
    statusBar()->showMessage(tr("Python installed: %1").arg(QDir::toNativeSeparators(python)), kStatusMessageMs);
    if (projectRoot_.isEmpty() || !findPythonInterpreter(projectRoot_, [](const QString& path) { return QFileInfo(path).isFile(); }, {}).isEmpty()) {
        return;
    }
    const auto answer = QMessageBox::question(this, tr("Download Python"),
                                              tr("Create a .venv for %1 with the new Python?").arg(QFileInfo(projectRoot_).fileName()));
    if (answer == QMessageBox::Yes) {
        createProjectVenv(python);
    }
}

void MainWindow::createProjectVenv(const QString& baseInterpreter) {
    // 照新專案選的環境工具（自動、venv、uv、virtualenv、conda）；找程式與 conda 要的版本要讀很多資料夾、啟動 Python，
    // 放到工作執行緒；回來時專案換了就不建。
    // Follow the environment tool chosen for new projects. Finding the programs and the Python version conda needs
    // reads many folders and starts Python, so it runs on a worker; if the project changed meanwhile, nothing is created.
    constexpr int kVersionTimeoutMs = 10000;
    const EnvironmentTool chosen =
        environmentToolFromName(openSettings()->value(QLatin1StringView(kEnvironmentToolKey)).toString());
    auto* watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root = projectRoot_] {
        watcher->deleteLater();
        if (root.isEmpty() || root != projectRoot_ || watcher->result().isEmpty()) {
            return;
        }
        runVenvCommand(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([chosen, baseInterpreter, root = projectRoot_] {
        const EnvironmentPrograms programs = findEnvironmentPrograms(
            QProcessEnvironment::systemEnvironment(), root, [](const QString& path) { return QFileInfo(path).isFile(); });
        EnvironmentRequest request{environmentToolAvailable(chosen, programs) ? chosen : EnvironmentTool::Automatic,
                                   baseInterpreter, QDir(root).filePath(QStringLiteral(".venv")), {}};
        if (request.tool == EnvironmentTool::Conda && !baseInterpreter.isEmpty()) {
            QProcess version;
            version.setProcessChannelMode(QProcess::MergedChannels);
            version.start(baseInterpreter, {QStringLiteral("--version")});
            if (version.waitForFinished(kVersionTimeoutMs)) {
                request.pythonVersion = pythonVersionForConda(QString::fromLocal8Bit(version.readAll()));
            }
        }
        QStringList command = environmentCommand(request, programs);
        return command.isEmpty() ? venvCommand(baseInterpreter, request.target, programs.uv) : command;
    }));
}

void MainWindow::runVenvCommand(const QStringList& command) {
    appendLog(QStringLiteral("> ") + command.join(u' '));
    auto* process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setWorkingDirectory(projectRoot_);
    connect(process, &QProcess::readyReadStandardOutput, this,
            [this, process] { appendLog(QString::fromLocal8Bit(process->readAllStandardOutput())); });
    connect(process, &QProcess::finished, this, [this, process](int exitCode, QProcess::ExitStatus status) {
        process->deleteLater();
        const bool ok = status == QProcess::NormalExit && exitCode == 0;
        statusBar()->showMessage(ok ? tr("Created .venv; the project now uses it") : tr("Creating .venv failed; see the Log"),
                                 kStatusMessageMs);
        if (ok) {
            // 語言伺服器與終端機下次啟動就會用新的環境 / Language servers and terminals pick up the new environment next time.
            PythonDiscovery::instance().refresh();
        }
    });
    // 程式啟動不了時不會有 finished：在這裡回報並釋放行程 / A program that never starts emits no finished: report and
    // release the process here.
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            appendLog(process->errorString());
            statusBar()->showMessage(tr("Creating .venv failed; see the Log"), kStatusMessageMs);
        }
    });
    process->start(command.first(), command.mid(1));
}

}  // namespace je
