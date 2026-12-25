#pragma once

#include <QMimeData>
#include <QStringList>
#include <QUrl>

namespace je {

/// 拖曳或剪貼簿裡的檔案與資料夾，不含網址 / The files and folders of a drag or the clipboard, without web addresses.
inline QStringList localFiles(const QMimeData* data) {
    QStringList paths;
    if (data != nullptr) {
        for (const QUrl& url : data->urls()) {
            if (url.isLocalFile()) {
                paths.append(url.toLocalFile());
            }
        }
    }
    return paths;
}

}  // namespace je
