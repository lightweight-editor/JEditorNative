// MainWindow 找不到 Python 時的處理：下載安裝、選直譯器，裝好後為專案建立 .venv。
// What MainWindow does when there is no Python: download and install one or choose an interpreter,
// then offer a .venv for the project.

#include "core/Interpreter.h"
#include "core/ProjectLifecycle.h"
#include "core/Settings.h"
#include "ui/DownloadPythonDialog.h"
#include "ui/InterpreterPage.h"
#include "ui/MainWindow.h"
#include "ui/PythonDiscovery.h"

#include <QDir>
#include <QEventLoop>
#include <QTimer>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QStatusBar>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kDiscoveryWaitMs = 8000;

}  // namespace

void MainWindow::offerPythonSetup(const QString& title) {
    // 還沒找過時先完整找一次（uv、py 啟動器），最多等幾秒；這是使用者要執行時才發生
    // Run the full search once if it never ran (uv, the py launcher), waiting a few seconds at most;
    // this happens only when the user asks to run something.
    PythonDiscovery& discovery = PythonDiscovery::instance();
    if (!discovery.hasScanned()) {
        QEventLoop loop;
        QTimer::singleShot(kDiscoveryWaitMs, &loop, &QEventLoop::quit);
        connect(&discovery, &PythonDiscovery::updated, &loop, &QEventLoop::quit);
        discovery.ensureScanned();
        if (discovery.isScanning()) {
            loop.exec();
        }
    }
    const QStringList found = discovery.interpreters();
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
    const QString target = QDir(projectRoot_).filePath(QStringLiteral(".venv"));
    const QStringList command = venvCommand(baseInterpreter, target, PythonDiscovery::instance().tools().uv);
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
