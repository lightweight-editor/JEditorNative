#pragma once

#include <QList>
#include <QString>

namespace je {

struct RemoteHost {
    enum class Kind { Ssh, Docker };
    static constexpr int kMaxProfiles = 32;
    static constexpr int kDefaultPort = 22;
    static constexpr int kMaxPort = 65535;

    Kind kind = Kind::Ssh;
    QString name;
    QString address;
    int port = kDefaultPort;
    QString project;
    QString root;
    QString python = QStringLiteral("python3");

    bool valid() const;
    QString destination() const;
    QString relativeFile(const QString& localFile) const;
    QString localPath(const QString& remotePath) const;

    /// 只在工作執行緒檢查實際目錄與連結。檔案本身可以還沒建立。
    /// Inspect directories and links on a worker only. The file itself may be new.
    QString checkedFile(const QString& relativePath) const;

    friend bool operator==(const RemoteHost&, const RemoteHost&) = default;
};

bool remoteRelativePathAllowed(const QString& path);
QList<RemoteHost> remoteHosts(const QString& project);
void saveRemoteHosts(const QString& project, const QList<RemoteHost>& hosts);

}  // namespace je
