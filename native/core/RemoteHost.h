#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace je {

struct RemoteHost {
    /// Ssh 與 Docker 在主機上執行 Python；其餘只收檔案（見 core/PlainUploads），所以只能用來部署。
    /// Ssh and Docker run Python on the host. The others only take files (see core/PlainUploads), so they serve
    /// deployment alone.
    enum class Kind { Ssh, Docker, Sftp, Ftp, Ftps };
    static constexpr int kMaxProfiles = 32;
    static constexpr int kDefaultPort = 22;
    static constexpr int kDefaultFtpPort = 21;
    static constexpr int kMaxPort = 65535;

    Kind kind = Kind::Ssh;
    QString name;
    QString address;
    int port = kDefaultPort;
    QString project;
    QString root;
    QString python = QStringLiteral("python3");
    /// 以下只有 Dev Container 用，不存進設定：容器裡的使用者、每個程式都要有的變數，以及專案資料夾本身就掛載在容器裡
    /// （不必上傳）。
    /// The rest is for Dev Containers only and never saved: the user inside the container, variables that every program
    /// gets, and that the project folder itself is mounted there, so nothing is uploaded.
    QString user{};
    QMap<QString, QString> environment{};
    bool shared = false;

    bool valid() const;
    bool uploadOnly() const { return kind != Kind::Ssh && kind != Kind::Docker; }
    /// 每次上傳都要問密碼 / The password is asked for every upload.
    bool needsPassword() const { return kind == Kind::Ftp || kind == Kind::Ftps; }
    QString destination() const;
    /// 給使用者看的簡稱：位址，或「Dev Container」（容器 ID 對人沒有意義）/ A short name for people: the address, or
    /// "Dev Container", since a container ID means nothing to them.
    QString label() const;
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
/// 能執行 Python 的主機 / The hosts that can run Python.
QList<RemoteHost> remoteHosts(const QString& project);
/// 全部主機，包含只收檔案的；存檔時要用這份，才不會漏掉。
/// Every host, those that only take files included. Save from this list, or they would be lost.
QList<RemoteHost> deploymentHosts(const QString& project);
void saveRemoteHosts(const QString& project, const QList<RemoteHost>& hosts);

/// 遠端專案資料夾的建議值：/home/<使用者>/<本機專案名稱>（root 是 /root/...）；名稱不能用時改用 project。
/// The suggested remote project folder: /home/<user>/<local project name> (/root/... for root); an unusable name
/// becomes "project".
QString defaultRemoteFolder(const QString& address, const QString& project);

/// Raspberry Pi 的預設 SSH 設定：pi@raspberrypi.local、連接埠 22、python3，名稱避開 taken 裡已用的。
/// The default SSH profile of a Raspberry Pi: pi@raspberrypi.local, port 22, python3, named apart from taken.
RemoteHost raspberryPiProfile(const QString& project, const QStringList& taken);

}  // namespace je
