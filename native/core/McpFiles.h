#pragma once

#include <QHash>
#include <QJsonObject>
#include <QStringList>

namespace je {

/// root 已經是實際路徑，連結也不能越界 / The root is canonical. Links cannot lead out of it.
QString mcpDiskPath(const QString& root, const QString& input);
QJsonObject readMcpFile(const QString& path, const QHash<QString, QString>& buffers = {});
QJsonObject listMcpFiles(const QStringList& files, const QJsonObject& arguments);
QJsonObject searchMcpFiles(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers, const QJsonObject& arguments);

}  // namespace je
