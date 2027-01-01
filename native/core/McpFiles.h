#pragma once

#include <QHash>
#include <QJsonObject>
#include <QStringList>

#include <atomic>

namespace je {

struct McpFileResult {
    QString text;
    bool error = false;
};

/// 根目錄可使用 macOS 系統別名，專案內部不跟隨連結。 / Allow macOS system aliases for the root, never links beneath it.
QString mcpDiskPath(const QString& root, const QString& input);
McpFileResult readMcpFile(const QString& root, const QString& input, const QHash<QString, QString>& buffers = {});
McpFileResult listMcpFiles(const QStringList& files, const QJsonObject& arguments);
McpFileResult searchMcpFiles(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers, const QJsonObject& arguments,
                             const std::atomic_bool* cancel = nullptr);

}  // namespace je
