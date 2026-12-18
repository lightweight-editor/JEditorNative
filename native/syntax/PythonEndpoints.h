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

/// 只讀原始碼，不匯入專案。前綴只取同一檔案裡 Blueprint／APIRouter 的字串參數，Django 的 include() 不展開。
/// Source only, never importing the project. Prefixes come only from string arguments of a Blueprint or
/// APIRouter in the same file, and Django include() is not followed.
QList<HttpEndpoint> pythonEndpoints(const QString& text, const QString& file);

/// 在工作執行緒掃描專案；files 相對於 root，已開啟的檔案用 buffers 裡未存檔的內容。
/// Scan a project on a worker. files are relative to root, and open files use the unsaved text in buffers.
EndpointScan scanEndpoints(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers,
                           const std::atomic_bool& cancel);

}  // namespace je
