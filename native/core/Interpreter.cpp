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

QProcessEnvironment activatedEnvironment(const QProcessEnvironment& base, const QString& projectRoot,
                                         const FileExists& exists) {
    QProcessEnvironment environment = base;
    for (const QString& binDir : virtualEnvBinDirs(projectRoot)) {
        if (!exists(pythonIn(binDir))) {
            continue;
        }
        const QString path = environment.value(QStringLiteral("PATH"));
        const QString nativeBin = QDir::toNativeSeparators(binDir);
        environment.insert(QStringLiteral("PATH"), path.isEmpty() ? nativeBin : nativeBin + QDir::listSeparator() + path);
        environment.insert(QStringLiteral("VIRTUAL_ENV"), QDir::toNativeSeparators(QFileInfo(binDir).path()));
        // PYTHONHOME 會讓虛擬環境的 Python 找錯標準函式庫 / PYTHONHOME would point the venv's Python at the wrong stdlib.
        environment.remove(QStringLiteral("PYTHONHOME"));
        break;
    }
    return environment;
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
