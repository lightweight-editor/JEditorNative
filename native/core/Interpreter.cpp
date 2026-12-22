#include "core/Interpreter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#include <utility>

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

QString executableName(const QString& base) {
#ifdef Q_OS_WIN
    return base + QStringLiteral(".exe");
#else
    return base;
#endif
}

QString venvPython(const QString& venvRoot) {
#ifdef Q_OS_WIN
    return QDir(venvRoot).filePath(QStringLiteral("Scripts/python.exe"));
#else
    return QDir(venvRoot).filePath(QStringLiteral("bin/python"));
#endif
}

bool isPythonEnvironment(const QString& python) {
    const QFileInfo file(python);
    const QString target = file.canonicalFilePath();
    if (!file.isAbsolute() || !file.isFile() || target.isEmpty()) {
        return false;
    }
    // 虛擬環境的 python 可能是連到別處的連結，所以先看連結所在的資料夾
    // A virtual environment's python may link elsewhere, so the folder holding the link is checked first.
    const QDir folder = file.absoluteDir();
    if (folder.exists(QStringLiteral("pyvenv.cfg")) || folder.exists(QStringLiteral("../pyvenv.cfg"))) {
        return true;
    }
    const QDir home = QFileInfo(target).absoluteDir();
    return home.exists(QStringLiteral("Lib/site-packages"))
           || !QDir(home.filePath(QStringLiteral("../lib"))).entryList({QStringLiteral("python3*")}, QDir::Dirs).isEmpty();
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
#ifdef Q_OS_WIN
    const QStringList pathCandidates = {
        QStandardPaths::findExecutable("python"),
        QStandardPaths::findExecutable("python3"),
    };
#else
    // 很多 Linux 發行版只有 python3；舊系統的 python 可能還是 Python 2
    // Many Linux distributions ship only python3, and on older systems python may still be Python 2.
    const QStringList pathCandidates = {
        QStandardPaths::findExecutable("python3"),
        QStandardPaths::findExecutable("python"),
    };
#endif
    return findPythonInterpreter(
        projectRoot, [](const QString& path) { return QFileInfo(path).isFile(); }, pathCandidates);
}

QString withSearchFolders(const QString& path, const QStringList& folders) {
    QStringList entries = path.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    QStringList missing;
    for (const QString& folder : folders) {
        if (!folder.isEmpty() && !entries.contains(folder) && !missing.contains(folder)) {
            missing.append(folder);
        }
    }
    entries = missing + entries;
    return entries.join(QDir::listSeparator());
}

QStringList loginToolFolders() {
    QStringList folders;
#ifdef Q_OS_MACOS
    // 順序和登入殼層相同：Homebrew（brew shellenv 放最前面）、path_helper 讀的 /etc/paths 與 /etc/paths.d，
    // 再來是 Claude Code、uv、pipx 等安裝命令列工具的 ~/.local/bin
    // The login shell's order: Homebrew (brew shellenv puts it first), then /etc/paths and /etc/paths.d as
    // path_helper reads them, then ~/.local/bin where Claude Code, uv, pipx and others install their commands.
    folders << QStringLiteral("/opt/homebrew/bin") << QStringLiteral("/opt/homebrew/sbin");
    QStringList lists{QStringLiteral("/etc/paths")};
    const QDir listFolder(QStringLiteral("/etc/paths.d"));
    for (const QString& name : listFolder.entryList(QDir::Files, QDir::Name)) {
        lists.append(listFolder.filePath(name));
    }
    for (const QString& list : std::as_const(lists)) {
        QFile file(list);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            for (const QByteArray& line : file.readAll().split('\n')) {
                folders.append(QFile::decodeName(line.trimmed()));
            }
        }
    }
    folders.append(QDir::home().filePath(QStringLiteral(".local/bin")));
    folders.removeIf([](const QString& folder) { return !QDir::isAbsolutePath(folder) || !QFileInfo(folder).isDir(); });
#endif
    return folders;
}

}  // namespace je
