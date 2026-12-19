#include "core/PythonInstaller.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>

#include <algorithm>

namespace je {

namespace {

constexpr int kOldestMinor = 10;
constexpr qint64 kHashChunk = 1024 * 1024;

// 3.13 與 3.14 的 SHA-256 取自 python.org 的發行檔案資料（/api/v2/downloads/release_file/）；3.10–3.12 的最後
// 一個 Windows 安裝程式在 python.org 只公布 MD5，SHA-256 是從 python.org 下載、核對過公布的 MD5 之後算出來的。
// 之後的安全性更新只發原始碼，所以這三版不會再有新的安裝程式。
// The 3.13 and 3.14 digests come from python.org's release-file data (/api/v2/downloads/release_file/).
// For 3.10–3.12 python.org publishes only an MD5 for the last Windows installer; their SHA-256 was
// computed from python.org's download after checking that MD5. Later security releases of those
// versions are source-only, so these installers will not change.
const QList<PythonRelease> kPinned = {
    {"3.14.11", 14, "https://www.python.org/ftp/python/3.14.11/python-3.14.11-amd64.exe",
     "6151191bc5710e215e92edd214056313415330105e563c8028b78054539dabae", 33396784},
    {"3.13.17", 13, "https://www.python.org/ftp/python/3.13.17/python-3.13.17-amd64.exe",
     "5da012101ba2e17113a9a1cd901e9ce1441086f2b7ecb5de06ec94163899a190", 29941280},
    {"3.12.10", 12, "https://www.python.org/ftp/python/3.12.10/python-3.12.10-amd64.exe",
     "67b5635e80ea51072b87941312d00ec8927c4db9ba18938f7ad2d27b328b95fb", 26964224},
    {"3.11.9", 11, "https://www.python.org/ftp/python/3.11.9/python-3.11.9-amd64.exe",
     "5ee42c4eee1e6b4464bb23722f90b45303f79442df63083f05322f1785f5fdde", 26216840},
    {"3.10.11", 10, "https://www.python.org/ftp/python/3.10.11/python-3.10.11-amd64.exe",
     "d8dede5005564b408ba50317108b765ed9c3c510342a598f9fd42681cbe0648b", 29037240},
};

bool isStableVersion(const QString& version) {
    static const QRegularExpression stable(QStringLiteral(R"(^3\.\d+\.\d+$)"));
    return stable.match(version).hasMatch();
}

}  // namespace

const QList<PythonRelease>& pinnedPythonReleases() {
    return kPinned;
}

const PythonRelease* pinnedRelease(int minor) {
    for (const PythonRelease& release : kPinned) {
        if (release.minor == minor) {
            return &release;
        }
    }
    return nullptr;
}

QList<OfferedPython> defaultOfferedPythons() {
    QList<OfferedPython> offered;
    for (const PythonRelease& release : kPinned) {
        offered.append({QStringLiteral("3.%1").arg(release.minor), release.minor, false});
    }
    if (!offered.isEmpty()) {
        offered.first().recommended = true;
    }
    return offered;
}

QList<OfferedPython> parseUvDownloads(const QByteArray& json) {
    // 每個次版本只留最新的修補版 / Only the newest patch of each minor is kept.
    QMap<int, std::pair<int, QString>> newest;
    for (const QJsonValue& value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject entry = value.toObject();
        const QString version = entry.value("version").toString();
        if (entry.value("implementation").toString() != QStringLiteral("cpython")
            || entry.value("variant").toString() != QStringLiteral("default") || !isStableVersion(version)) {
            continue;
        }
        const QJsonObject parts = entry.value("version_parts").toObject();
        const int minor = parts.value("minor").toInt();
        const int patch = parts.value("patch").toInt();
        if (parts.value("major").toInt() != 3 || minor < kOldestMinor) {
            continue;
        }
        if (!newest.contains(minor) || newest.value(minor).first < patch) {
            newest.insert(minor, {patch, version});
        }
    }
    QList<OfferedPython> offered;
    for (auto it = newest.cend(); it != newest.cbegin();) {
        --it;
        offered.append({it.value().second, it.key(), false});
    }
    if (!offered.isEmpty()) {
        offered.first().recommended = true;
    }
    return offered;
}

QList<InstalledPython> parseUvInstalled(const QByteArray& json) {
    QList<InstalledPython> installed;
    for (const QJsonValue& value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject entry = value.toObject();
        const QString path = entry.value("path").toString();
        if (entry.value("implementation").toString() == QStringLiteral("cpython") && !path.isEmpty()) {
            installed.append({entry.value("version").toString(), QDir::cleanPath(QDir::fromNativeSeparators(path))});
        }
    }
    return installed;
}

QList<InstallStrategy> availableStrategies(const InstallTools& tools, int minor) {
    QList<InstallStrategy> strategies;
    if (!tools.uv.isEmpty()) {
        strategies.append(InstallStrategy::Uv);
    }
    if (!tools.winget.isEmpty()) {
        strategies.append(InstallStrategy::Winget);
    }
    if (!tools.curl.isEmpty() && pinnedRelease(minor) != nullptr) {
        strategies.append(InstallStrategy::PythonOrg);
    }
    return strategies;
}

QString strategyName(InstallStrategy strategy) {
    switch (strategy) {
    case InstallStrategy::Uv:
        return QStringLiteral("uv");
    case InstallStrategy::Winget:
        return QStringLiteral("winget");
    case InstallStrategy::PythonOrg:
        break;
    }
    return QStringLiteral("python.org");
}

QStringList uvInstallCommand(const QString& uv, const QString& version) {
    return {uv, QStringLiteral("python"), QStringLiteral("install"), version};
}

QStringList uvInstalledListCommand(const QString& uv) {
    return {uv, QStringLiteral("python"), QStringLiteral("list"), QStringLiteral("--only-installed"),
            QStringLiteral("--output-format"), QStringLiteral("json")};
}

QStringList wingetInstallCommand(const QString& winget, int minor) {
    return {winget, QStringLiteral("install"), QStringLiteral("--id"), QStringLiteral("Python.Python.3.%1").arg(minor),
            QStringLiteral("--scope"), QStringLiteral("user"), QStringLiteral("--silent"),
            QStringLiteral("--accept-package-agreements"), QStringLiteral("--accept-source-agreements")};
}

QStringList curlDownloadCommand(const QString& curl, const PythonRelease& release, const QString& target) {
    // 只走 HTTPS（轉址也一樣），TLS 1.2 以上；失敗時 curl 以非零結束，不留下半個檔案
    // HTTPS only, redirects included, TLS 1.2 or newer; on failure curl exits non-zero.
    return {curl, QStringLiteral("--fail"), QStringLiteral("--location"), QStringLiteral("--proto"), QStringLiteral("=https"),
            QStringLiteral("--tlsv1.2"), QStringLiteral("--silent"), QStringLiteral("--show-error"), QStringLiteral("-o"),
            QDir::toNativeSeparators(target), release.url};
}

QStringList pythonOrgInstallCommand(const QString& installer) {
    // 只裝給目前使用者，不需要系統管理員權限，不改 PATH / Per user, no administrator rights, PATH untouched.
    return {QDir::toNativeSeparators(installer), QStringLiteral("/quiet"), QStringLiteral("InstallAllUsers=0"),
            QStringLiteral("PrependPath=0"), QStringLiteral("Include_launcher=1"), QStringLiteral("Include_test=0")};
}

QString fileSha256(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        // 讀取失敗時位置不會前進，不中止就會無限迴圈。
        // A failed read does not advance the position, so stop instead of looping forever.
        const QByteArray chunk = file.read(kHashChunk);
        if (chunk.isEmpty()) {
            return {};
        }
        hash.addData(chunk);
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool verifyDownload(const QString& path, const PythonRelease& release, QString* error) {
    const QFileInfo info(path);
    if (!info.isFile()) {
        *error = QStringLiteral("the download is missing");
        return false;
    }
    if (release.size > 0 && info.size() != release.size) {
        *error = QStringLiteral("size %1 bytes, expected %2").arg(info.size()).arg(release.size);
        return false;
    }
    const QString digest = fileSha256(path);
    if (digest.compare(release.sha256, Qt::CaseInsensitive) != 0) {
        *error = QStringLiteral("SHA-256 %1, expected %2").arg(digest, release.sha256);
        return false;
    }
    return true;
}

QStringList uvCandidates(const QProcessEnvironment& environment, const QString& projectRoot) {
#ifdef Q_OS_WIN
    const QString name = QStringLiteral("uv.exe");
    const QString venvBin = QStringLiteral("Scripts");
#else
    const QString name = QStringLiteral("uv");
    const QString venvBin = QStringLiteral("bin");
#endif
    QStringList candidates;
    for (const QString& directory : environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
        candidates.append(QDir(directory).filePath(name));
    }
    if (!projectRoot.isEmpty()) {
        candidates.append(QDir(projectRoot).filePath(QStringLiteral(".venv/") + venvBin + u'/' + name));
    }
    const QString home = environment.value(QStringLiteral("USERPROFILE"), environment.value(QStringLiteral("HOME")));
    if (!home.isEmpty()) {
        candidates.append(QDir(home).filePath(QStringLiteral(".local/bin/") + name));
        candidates.append(QDir(home).filePath(QStringLiteral(".cargo/bin/") + name));
    }
    const QString localAppData = environment.value(QStringLiteral("LOCALAPPDATA"));
    if (!localAppData.isEmpty()) {
        candidates.append(QDir(localAppData).filePath(QStringLiteral("Programs/uv/") + name));
    }
    for (QString& candidate : candidates) {
        candidate = QDir::cleanPath(QDir::fromNativeSeparators(candidate));
    }
    candidates.removeDuplicates();
    return candidates;
}

QStringList pythonOrgInstalls(const QString& programsPythonDir) {
    // 依次版本數字由新到舊；單純的字母倒序會把 Python39 排在 Python314 前面。
    // Newest minor first by number: plain reversed name order would put Python39 ahead of Python314.
    static const QRegularExpression folderMinor(QStringLiteral(R"(^Python3(\d+))"), QRegularExpression::CaseInsensitiveOption);
    const auto minorOf = [](const QString& folder) {
        const QRegularExpressionMatch match = folderMinor.match(folder);
        return match.hasMatch() ? match.captured(1).toInt() : 0;
    };
    QStringList found;
    const QDir root(programsPythonDir);
    QStringList folders = root.entryList({QStringLiteral("Python3*")}, QDir::Dirs, QDir::Name | QDir::Reversed);
    std::stable_sort(folders.begin(), folders.end(),
                     [&minorOf](const QString& left, const QString& right) { return minorOf(left) > minorOf(right); });
    for (const QString& folder : std::as_const(folders)) {
        const QString python = root.filePath(folder + QStringLiteral("/python.exe"));
        if (QFileInfo(python).isFile()) {
            found.append(QDir::cleanPath(python));
        }
    }
    return found;
}

int pythonMinorFromVersionText(const QString& text) {
    static const QRegularExpression version(QStringLiteral(R"(\b3\.(\d+))"));
    const QRegularExpressionMatch match = version.match(text);
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

}  // namespace je
