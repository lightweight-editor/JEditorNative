#pragma once

#include <QList>
#include <QString>
#include <QStringList>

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
/// 遠端的程式：只接受簡單的指令名稱或 POSIX 絕對路徑 / A program on the host: a plain command name or an absolute
/// POSIX path only.
bool remoteProgramAllowed(const QString& program);
QList<RemoteHost> remoteHosts(const QString& project);
void saveRemoteHosts(const QString& project, const QList<RemoteHost>& hosts);

/// 遠端專案資料夾的建議值：/home/<使用者>/<本機專案名稱>（root 是 /root/...）；名稱不能用時改用 project。
/// The suggested remote project folder: /home/<user>/<local project name> (/root/... for root); an unusable name
/// becomes "project".
QString defaultRemoteFolder(const QString& address, const QString& project);

/// Raspberry Pi 的預設 SSH 設定：pi@raspberrypi.local、連接埠 22、python3，名稱避開 taken 裡已用的。
/// The default SSH profile of a Raspberry Pi: pi@raspberrypi.local, port 22, python3, named apart from taken.
RemoteHost raspberryPiProfile(const QString& project, const QStringList& taken);

}  // namespace je
