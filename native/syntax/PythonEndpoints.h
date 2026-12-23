#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>

namespace je {

/// 一個 HTTP 端點：Flask／FastAPI 的路由裝飾器，或 Django urls.py 裡的 path()。
/// One HTTP endpoint: a Flask or FastAPI route decorator, or a path() call in a Django urls.py.
struct HttpEndpoint {
    enum class Framework { Unknown, Flask, FastApi, Django };

    Framework framework = Framework::Unknown;
    /// 大寫的 HTTP 方法；空白表示任何方法，WebSocket 是 "WS"。
    /// Upper-case HTTP methods. Empty means any method and a WebSocket is "WS".
    QStringList methods;
    QString path;
    QString handler;
    QString file;
    int line = 0;
    int column = 0;
};

struct EndpointScan {
    QList<HttpEndpoint> endpoints;
    /// 檔案或端點數超過上限，清單不完整 / The file or endpoint limit was reached, so the list is partial.
    bool limited = false;
};

/// 只讀原始碼，不匯入專案。這個版本只看一個檔案，掛載到別的檔案的前綴由 scanEndpoints 處理。
/// Source only, never importing the project. This one sees a single file; scanEndpoints adds the prefixes of mounts elsewhere.
QList<HttpEndpoint> pythonEndpoints(const QString& text, const QString& file);

/// 在工作執行緒掃描專案；files 相對於 root，已開啟的檔案用 buffers 裡未存檔的內容。跟隨 Django 的 include()、
/// include_router、register_blueprint 與 mount；讀不出來的前綴顯示成 …，掛載多次的路由每個網址各一項。
/// Scan a project on a worker. files are relative to root, and open files use the unsaved text in buffers. It follows Django's
/// include(), include_router, register_blueprint and mount. A prefix that cannot be read shows as …, and a route that is mounted
/// several times has one entry for each URL.
EndpointScan scanEndpoints(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers,
                           const std::atomic_bool& cancel);

}  // namespace je
