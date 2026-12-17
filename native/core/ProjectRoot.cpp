#include "core/ProjectRoot.h"

#include <QDir>
#include <QFileInfo>

namespace je {

const QStringList& projectMarkers() {
    static const QStringList markers = {".git", "pyproject.toml", "setup.py", "setup.cfg", ".venv", ".idea", "requirements.txt"};
    return markers;
}

QString findProjectRoot(const QString& startDir, const FileExists& exists) {
    const QString start = QDir::cleanPath(startDir);
    QString current = start;
    while (!current.isEmpty()) {
        const QDir dir(current);
        for (const QString& marker : projectMarkers()) {
            if (exists(dir.filePath(marker))) {
                return current;
            }
        }
        const QString parent = QFileInfo(current).absolutePath();
        if (parent == current || QDir(current).isRoot()) {
            break;
        }
        current = QDir::cleanPath(parent);
    }
    return start;
}

QString findProjectRoot(const QString& startDir) {
    return findProjectRoot(startDir, [](const QString& path) { return QFileInfo::exists(path); });
}

}  // namespace je
