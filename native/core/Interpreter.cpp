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
        // conda 環境的 python.exe 在環境根目錄，不在 Scripts / A conda environment keeps python.exe at its root, not in Scripts.
        dirs.append(QDir::cleanPath(root.filePath(name)));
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
        const bool scripts = QFileInfo(binDir).fileName().compare(QStringLiteral("Scripts"), Qt::CaseInsensitive) == 0
                             || QFileInfo(binDir).fileName() == QLatin1String("bin");
        const QString envDir = scripts ? QFileInfo(binDir).path() : binDir;
        // conda 環境還要 Library/bin（DLL）與 Scripts（工具）/ A conda environment also needs Library/bin (DLLs) and Scripts (tools).
        QStringList entries{QDir::toNativeSeparators(binDir)};
        if (!scripts) {
            entries << QDir::toNativeSeparators(envDir + QStringLiteral("/Library/bin"))
                    << QDir::toNativeSeparators(envDir + QStringLiteral("/Scripts"));
        }
        const QString prefix = entries.join(QDir::listSeparator());
        environment.insert(QStringLiteral("PATH"), path.isEmpty() ? prefix : prefix + QDir::listSeparator() + path);
        environment.insert(QStringLiteral("VIRTUAL_ENV"), QDir::toNativeSeparators(envDir));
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
