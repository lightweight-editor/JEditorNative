#include "core/Interpreter.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace je {

namespace {

const QStringList& venvNames() {
    static const QStringList names = {".venv", "venv", "env"};
    return names;
}

QString pythonIn(const QString& binDir) {
#ifdef Q_OS_WIN
    return QDir(binDir).filePath("python.exe");
#else
    return QDir(binDir).filePath("python");
#endif
}

}  // namespace

QStringList virtualEnvBinDirs(const QString& projectRoot) {
    QStringList dirs;
    if (projectRoot.isEmpty()) {
        return dirs;
    }
    const QDir root(projectRoot);
    for (const QString& name : venvNames()) {
#ifdef Q_OS_WIN
        dirs.append(QDir::cleanPath(root.filePath(name + "/Scripts")));
#else
        dirs.append(QDir::cleanPath(root.filePath(name + "/bin")));
#endif
    }
    return dirs;
}

QString findPythonInterpreter(const QString& projectRoot, const FileExists& exists, const QStringList& pathCandidates) {
    for (const QString& binDir : virtualEnvBinDirs(projectRoot)) {
        const QString candidate = pythonIn(binDir);
        if (exists(candidate)) {
            return candidate;
        }
    }
    for (const QString& candidate : pathCandidates) {
        if (!candidate.isEmpty()) {
            return candidate;
        }
    }
    return {};
}

QString findPythonInterpreter(const QString& projectRoot) {
    const QStringList pathCandidates = {
        QStandardPaths::findExecutable("python"),
        QStandardPaths::findExecutable("python3"),
    };
    return findPythonInterpreter(
        projectRoot, [](const QString& path) { return QFileInfo(path).isFile(); }, pathCandidates);
}

}  // namespace je
