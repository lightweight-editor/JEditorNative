#include "core/RemoteHost.h"

#include "core/LspTypes.h"
#include "core/Settings.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <iterator>

namespace je {

namespace {

constexpr int kMaxPathBytes = 1024;
constexpr int kMaxNameBytes = 255;
constexpr int kMaxDepth = 64;
constexpr int kMaxSettingsBytes = 128 * 1024;
// Raspberry Pi OS 用 mDNS 公告這個名稱；Imager 讓使用者改，但 pi 與 raspberrypi 仍是預設。
// Raspberry Pi OS announces this name over mDNS; Imager lets users change it, but pi and raspberrypi stay the defaults.
constexpr char kPiName[] = "Raspberry Pi";
constexpr char kPiUser[] = "pi";
constexpr char kPiAddress[] = "pi@raspberrypi.local";

bool portableName(const QString& name) {
    // 避免 Windows 裝置名稱、替代資料流及確認視窗中看不出來的路徑。
    // Reject Windows device names, alternate data streams and visually ambiguous confirmation text.
    static const QRegularExpression unsafe(QStringLiteral(R"re([\p{C}<>:"\\|?*\x{2028}\x{2029}])re"));
    static const QRegularExpression device(QStringLiteral(R"(\A(?:CON|PRN|AUX|NUL|COM[0-9¹²³]|LPT[0-9¹²³]) *(?:\.|\z))"),
                                           QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && !name.startsWith(u'.') && !name.endsWith(u'.') && name.trimmed() == name
           && name.toUtf8().size() <= kMaxNameBytes && !unsafe.match(name).hasMatch() && !device.match(name).hasMatch();
}

bool plainFile(const QFileInfo& info) {
    return !info.isSymLink() && !info.isJunction() && !info.isShortcut();
}

struct KindName {
    RemoteHost::Kind kind;
    const char* key;
    const char* label;
};

constexpr KindName kKindNames[] = {
    {RemoteHost::Kind::Ssh, "ssh", "SSH"},    {RemoteHost::Kind::Docker, "docker", "Docker"}, {RemoteHost::Kind::Sftp, "sftp", "SFTP"},
    {RemoteHost::Kind::Ftp, "ftp", "FTP"},    {RemoteHost::Kind::Ftps, "ftps", "FTPS"},
};

const KindName& nameOf(RemoteHost::Kind kind) {
    return *std::find_if(std::begin(kKindNames), std::end(kKindNames), [kind](const KindName& name) { return name.kind == kind; });
}

bool acceptProfile(const QString& project, const RemoteHost& host, QSet<QString>& used) {
    if (!host.valid() || project != host.project || used.contains(host.name) || used.size() >= RemoteHost::kMaxProfiles) {
        return false;
    }
    used.insert(host.name);
    return true;
}

}  // namespace

bool remoteProgramAllowed(const QString& program) {
    // 只有直譯器名稱會出現在 SSH 的遠端命令中。專案路徑一律編碼後傳遞。
    // Only the interpreter name appears literally in the SSH command. Project paths travel encoded.
    static const QRegularExpression executable(QStringLiteral(
        R"(\A(?:(?:/[A-Za-z0-9_.+-]+)*/)?[A-Za-z0-9_][A-Za-z0-9_.+-]*\z)"));
    return program.size() <= kMaxNameBytes && executable.match(program).hasMatch() && QDir::cleanPath(program) == program;
}

bool remoteRelativePathAllowed(const QString& path) {
    if (path.isEmpty() || path.size() > kMaxPathBytes || path.toUtf8().size() > kMaxPathBytes || path.count(u'/') >= kMaxDepth) {
        return false;
    }
    const auto parts = path.split(u'/');
    return std::all_of(parts.cbegin(), parts.cend(), portableName);
}

bool RemoteHost::valid() const {
    static const QRegularExpression ssh(QStringLiteral(
        R"(\A[A-Za-z_][A-Za-z0-9_.-]*@[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?(?:\.[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?)*\z)"));
    static const QRegularExpression container(QStringLiteral(R"(\A[A-Za-z0-9][A-Za-z0-9_.-]*\z)"));
    if (!portableName(name) || name.contains(u'/') || !QDir::isAbsolutePath(project) || QDir::cleanPath(project) != project
        || project.startsWith("//") || project.startsWith(u':') || project.endsWith(u'/') || !root.startsWith(u'/')
        || !remoteRelativePathAllowed(root.mid(1)) || !remoteProgramAllowed(python) || address.size() > kMaxNameBytes) {
        return false;
    }
    if (kind == Kind::Docker) {
        static const QRegularExpression account(QStringLiteral(R"(\A(?:[A-Za-z0-9_][A-Za-z0-9_.-]*(?::[A-Za-z0-9_][A-Za-z0-9_.-]*)?)?\z)"));
        return container.match(address).hasMatch() && account.match(user).hasMatch();
    }
    return port > 0 && port <= kMaxPort && ssh.match(address).hasMatch();
}

QString RemoteHost::label() const {
    return shared ? name : address;
}

QString RemoteHost::destination() const {
    if (shared) {
        return name;
    }
    const QString label = QString::fromLatin1(nameOf(kind).label) + u' ' + address;
    return kind == Kind::Docker ? label : label + u':' + QString::number(port);
}

QString RemoteHost::relativeFile(const QString& localFile) const {
    const auto path = QDir::fromNativeSeparators(localFile);
#ifdef Q_OS_WIN
    constexpr auto comparison = Qt::CaseInsensitive;
#else
    constexpr auto comparison = Qt::CaseSensitive;
#endif
    if (!valid() || !path.startsWith(project + u'/', comparison)) {
        return {};
    }
    const auto relative = path.mid(project.size() + 1);
    return remoteRelativePathAllowed(relative) ? relative : QString();
}

QString RemoteHost::localPath(const QString& remotePath) const {
    const auto relative = remotePath.startsWith(root + u'/') ? remotePath.mid(root.size() + 1) : remotePath;
    return valid() && remoteRelativePathAllowed(relative) ? project + u'/' + relative : QString();
}

QString RemoteHost::checkedFile(const QString& relativePath) const {
    if (!valid() || !remoteRelativePathAllowed(relativePath)) {
        return {};
    }
    const QFileInfo base(project);
    if (!base.isDir() || !plainFile(base) || pathKey(base.canonicalFilePath()) != pathKey(project)) {
        return {};
    }
    QString path = project;
    const auto components = relativePath.split(u'/');
    for (int i = 0; i < components.size(); ++i) {
        path += u'/' + components.at(i);
        const QFileInfo info(path);
        const bool last = i + 1 == components.size();
        if (!plainFile(info) || (last ? info.exists() && !info.isFile() : !info.isDir())) {
            return {};
        }
    }
    return path;
}

QList<RemoteHost> remoteHosts(const QString& project) {
    QList<RemoteHost> hosts = deploymentHosts(project);
    hosts.removeIf([](const RemoteHost& host) { return host.uploadOnly(); });
    return hosts;
}

QList<RemoteHost> deploymentHosts(const QString& project) {
    if (project.isEmpty()) {
        return {};
    }
    const auto bytes = openSettings()->value(projectKey(project, settings_keys::kRemoteHosts)).toByteArray();
    if (bytes.size() > kMaxSettingsBytes) {
        return {};
    }
    QSet<QString> names;
    QList<RemoteHost> hosts;
    for (const auto& value : QJsonDocument::fromJson(bytes).array()) {
        const auto item = value.toObject();
        const auto key = item.value("kind").toString();
        const auto* kind = std::find_if(std::begin(kKindNames), std::end(kKindNames),
                                        [&key](const KindName& name) { return key == QLatin1StringView(name.key); });
        if (kind == std::end(kKindNames)) {
            continue;
        }
        RemoteHost host;
        host.kind = kind->kind;
        host.name = item.value("name").toString();
        host.address = item.value("address").toString();
        if (host.kind != RemoteHost::Kind::Docker) {
            host.port = item.value("port").toInt();
        }
        if (!host.uploadOnly()) {
            host.python = item.value("python").toString();
        }
        host.root = item.value("root").toString();
        host.project = project;
        if (acceptProfile(project, host, names)) {
            hosts.append(host);
        }
    }
    return hosts;
}

QString defaultRemoteFolder(const QString& address, const QString& project) {
    static const QRegularExpression userName(QStringLiteral(R"(\A[A-Za-z_][A-Za-z0-9_.-]*\z)"));
    QString user = address.section(u'@', 0, 0);
    if (!address.contains(u'@') || !userName.match(user).hasMatch()) {
        user = QString::fromLatin1(kPiUser);
    }
    QString name = QFileInfo(project).fileName();
    if (!remoteRelativePathAllowed(name)) {
        name = QStringLiteral("project");
    }
    return (user == QStringLiteral("root") ? QStringLiteral("/root/") : QStringLiteral("/home/%1/").arg(user)) + name;
}

RemoteHost raspberryPiProfile(const QString& project, const QStringList& taken) {
    RemoteHost host;
    host.project = project;
    host.name = QString::fromLatin1(kPiName);
    for (int suffix = 2; taken.contains(host.name); ++suffix) {
        host.name = QString::fromLatin1(kPiName) + u' ' + QString::number(suffix);
    }
    host.address = QString::fromLatin1(kPiAddress);
    host.root = defaultRemoteFolder(host.address, project);
    return host;
}

void saveRemoteHosts(const QString& project, const QList<RemoteHost>& hosts) {
    if (project.isEmpty()) {
        return;
    }
    QSet<QString> names;
    QJsonArray array;
    for (const auto& host : hosts) {
        if (!acceptProfile(project, host, names)) {
            continue;
        }
        QJsonObject item{{"kind", nameOf(host.kind).key}, {"name", host.name}, {"address", host.address}, {"root", host.root}};
        if (!host.uploadOnly()) {
            item.insert("python", host.python);
        }
        if (host.kind != RemoteHost::Kind::Docker) {
            item.insert("port", host.port);
        }
        array.append(item);
    }
    openSettings()->setValue(projectKey(project, settings_keys::kRemoteHosts), QJsonDocument(array).toJson(QJsonDocument::Compact));
}

}  // namespace je
