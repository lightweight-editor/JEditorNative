#pragma once

#include <QDir>
#include <QFileInfo>

namespace je {

// 另一個用戶端可能剛建立同一層目錄。確認每層都可用，才建立下一層。
// A peer can create any missing parent first. Verify each directory before descending.
inline bool ensureSharedDirectory(const QString& path) {
    if (path.isEmpty()) return false;
    auto current = QDir(path).absolutePath();
    QStringList missing;
    while (!QFileInfo(current).isDir()) {
        const auto parent = QFileInfo(current).absolutePath();
        if (parent == current) return false;
        missing.prepend(current);
        current = parent;
    }
    for (const auto& folder : missing) {
        if (!QDir().mkdir(folder) && !QFileInfo(folder).isDir()) return false;
    }
    return true;
}

}  // namespace je
