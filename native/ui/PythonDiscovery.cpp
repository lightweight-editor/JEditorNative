#include "ui/PythonDiscovery.h"

#include "core/Packages.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>

namespace je {

namespace {

QString normalised(const QString& path) {
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

QString firstExisting(const QStringList& candidates) {
    for (const QString& candidate : candidates) {
        if (QFileInfo(candidate).isFile()) {
            return candidate;
        }
    }
    return {};
}

}  // namespace

PythonDiscovery::PythonDiscovery(QObject* parent) : QObject(parent) {}

PythonDiscovery& PythonDiscovery::instance() {
    static PythonDiscovery* discovery = new PythonDiscovery(QCoreApplication::instance());
    return *discovery;
}

InstallTools PythonDiscovery::tools() const {
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    InstallTools tools;
    tools.uv = firstExisting(uvCandidates(environment, QString()));
#ifdef Q_OS_WIN
    tools.winget = QStandardPaths::findExecutable(QStringLiteral("winget"));
    // 只用 Windows 自帶的 curl，不用 PATH 上可能被換掉的那一個 / Only Windows' own curl, never one found on PATH.
    const QString systemCurl = QDir(environment.value(QStringLiteral("SystemRoot"), QStringLiteral("C:/Windows")))
                                   .filePath(QStringLiteral("System32/curl.exe"));
    tools.curl = QFileInfo(systemCurl).isFile() ? normalised(systemCurl) : QString();
#endif
    return tools;
}

void PythonDiscovery::addFound(const QString& python) {
    if (python.isEmpty() || !QFileInfo(python).isFile()) {
        return;
    }
    const QString path = normalised(python);
    if (!interpreters_.contains(path, Qt::CaseInsensitive)) {
        interpreters_.append(path);
    }
}

void PythonDiscovery::ensureScanned() {
    if (!scanned_ && pending_ == 0) {
        refresh();
    }
}

void PythonDiscovery::refresh() {
    if (pending_ > 0) {
        return;
    }
    interpreters_.clear();
    // 快的部分同步做：PATH 與 python.org 的使用者安裝資料夾 / The quick part is synchronous: PATH and the python.org folders.
    addFound(QStandardPaths::findExecutable(QStringLiteral("python")));
    addFound(QStandardPaths::findExecutable(QStringLiteral("python3")));
    const QString localAppData = QProcessEnvironment::systemEnvironment().value(QStringLiteral("LOCALAPPDATA"));
    if (!localAppData.isEmpty()) {
        for (const QString& python : pythonOrgInstalls(QDir(localAppData).filePath(QStringLiteral("Programs/Python")))) {
            addFound(python);
        }
    }
    if (const QString uv = tools().uv; !uv.isEmpty()) {
        startProbe(uvInstalledListCommand(uv), &PythonDiscovery::parseUv);
    }
    if (const QString launcher = QStandardPaths::findExecutable(QStringLiteral("py")); !launcher.isEmpty()) {
        startProbe({launcher, QStringLiteral("-0p")}, &PythonDiscovery::parseLauncher);
    }
    if (pending_ == 0) {
        scanned_ = true;
        emit updated();
    }
}

void PythonDiscovery::startProbe(const QStringList& command, void (PythonDiscovery::*parse)(const QByteArray&)) {
    auto* process = new QProcess(this);
    ++pending_;
    connect(process, &QProcess::finished, this, [this, process, parse] {
        (this->*parse)(process->readAllStandardOutput());
        process->deleteLater();
        probeFinished();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            probeFinished();
        }
    });
    process->start(command.first(), command.mid(1));
}

void PythonDiscovery::parseUv(const QByteArray& output) {
    for (const InstalledPython& python : parseUvInstalled(output)) {
        addFound(python.path);
    }
}

void PythonDiscovery::parseLauncher(const QByteArray& output) {
    for (const QString& path : parsePyLauncherList(QString::fromLocal8Bit(output))) {
        addFound(path);
    }
}

void PythonDiscovery::probeFinished() {
    if (--pending_ == 0) {
        scanned_ = true;
        emit updated();
    }
}

}  // namespace je
