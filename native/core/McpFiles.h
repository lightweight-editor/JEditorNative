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

/// root 已經是實際路徑，連結也不能越界 / The root is canonical. Links cannot lead out of it.
QString mcpDiskPath(const QString& root, const QString& input);
McpFileResult readMcpFile(const QString& root, const QString& input, const QHash<QString, QString>& buffers = {});
McpFileResult listMcpFiles(const QStringList& files, const QJsonObject& arguments);
McpFileResult searchMcpFiles(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers, const QJsonObject& arguments,
                             const std::atomic_bool* cancel = nullptr);

}  // namespace je
