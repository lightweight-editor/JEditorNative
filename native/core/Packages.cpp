#include "core/Packages.h"

#include "core/PythonPackages.h"
#include "core/Settings.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimeZone>

#include <algorithm>
#include <cctype>

namespace je {

PackageEnvironment packageEnvironment(const QString& python) {
    if (python.isEmpty()) return {};
    const QFileInfo program(python);
    if (!program.isFile()) return {};
    const auto metadata = [](const QFileInfo& file) -> PackageEnvironment::File {
        if (!file.isFile()) return {};
        return {file.canonicalFilePath(), file.size(), file.birthTime(QTimeZone::UTC), file.lastModified(QTimeZone::UTC)};
    };
    PackageEnvironment result{python, metadata(program), {}};
    QDir parent = program.absoluteDir();
    const auto dir = parent.dirName();
    if ((dir == "bin" || dir.compare("Scripts", Qt::CaseInsensitive) == 0) && parent.cdUp()) {
        result.configuration = metadata(QFileInfo(parent.filePath("pyvenv.cfg")));
    }
    return result;
}

QList<PackageInfo> parsePackageList(const QByteArray& json, bool* ok) {
    if (ok) *ok = false;
    QList<PackageInfo> packages;
    // 略過 [notice] 等訊息，只解析一次 JSON。清單中任何一列不完整都不能當成成功。
    // Skip prefixes such as [notice] and parse JSON once. A partial list must not be reported as a success.
    qsizetype start = json.indexOf('[');
    while (start >= 0 && start + 1 < json.size() && std::isalpha(static_cast<unsigned char>(json.at(start + 1)))) {
        start = json.indexOf('[', start + 1);
    }
    if (start < 0) return {};
    const auto doc = QJsonDocument::fromJson(json.mid(start));
    if (!doc.isArray()) return {};
    for (const auto& value : doc.array()) {
        const auto object = value.toObject();
        const auto name = object.value("name").toString();
        const auto version = object.value("version").toString();
        if (!isValidPackageName(name) || version.trimmed().isEmpty()) return {};
        packages.append({name, version});
    }
    if (ok) *ok = true;
    std::sort(packages.begin(), packages.end(), [](const PackageInfo& left, const PackageInfo& right) {
        return left.name.compare(right.name, Qt::CaseInsensitive) < 0;
    });
    return packages;
}

bool interpreterHasPip(const QString& python) {
    // 虛擬環境：<venv>/Scripts/python.exe 與 <venv>/Lib/site-packages；一般安裝：<prefix>/python.exe 與 <prefix>/Lib
    // A venv: <venv>/Scripts/python.exe with <venv>/Lib/site-packages; an install: <prefix>/python.exe with <prefix>/Lib.
    const QDir binDir = QFileInfo(python).absoluteDir();
    for (const QString& candidate : {QStringLiteral("../Lib/site-packages/pip"), QStringLiteral("Lib/site-packages/pip")}) {
        if (QFileInfo(binDir.filePath(candidate)).isDir()) {
            return true;
        }
    }
    QDir lib(binDir.filePath(QStringLiteral("../lib")));
    for (const QString& version : lib.entryList({QStringLiteral("python3*")}, QDir::Dirs)) {
        if (QFileInfo(lib.filePath(version + QStringLiteral("/site-packages/pip"))).isDir()) {
            return true;
        }
    }
    return false;
}

QStringList packageCommand(const QString& python, const QStringList& arguments, bool hasPip, const QString& uv) {
    if (hasPip || uv.isEmpty()) {
        return QStringList{python, QStringLiteral("-m"), QStringLiteral("pip")} + arguments;
    }
    QStringList command{uv, QStringLiteral("pip")};
    command.append(arguments.value(0));
    command << QStringLiteral("--python") << python;
    command.append(arguments.mid(1));
    return command;
}

namespace {

constexpr char kPackageToolKey[] = "python/packageManager";

}  // namespace

QStringList packageCommandFor(PackageTool tool, const QString& python, const QStringList& arguments, bool hasPip,
                              const QString& uv) {
    switch (tool) {
    case PackageTool::Pip:
        return packageCommand(python, arguments, true, uv);
    case PackageTool::Uv:
        return packageCommand(python, arguments, uv.isEmpty(), uv);
    case PackageTool::Automatic:
        break;
    }
    return packageCommand(python, arguments, hasPip, uv);
}

PackageTool savedPackageTool() {
    const QString value = openSettings()->value(QLatin1StringView(kPackageToolKey)).toString();
    if (value == QLatin1String("pip")) {
        return PackageTool::Pip;
    }
    return value == QLatin1String("uv") ? PackageTool::Uv : PackageTool::Automatic;
}

void savePackageTool(PackageTool tool) {
    const auto settings = openSettings();
    if (tool == PackageTool::Automatic) {
        settings->remove(QLatin1StringView(kPackageToolKey));
    } else {
        settings->setValue(QLatin1StringView(kPackageToolKey), tool == PackageTool::Pip ? QStringLiteral("pip") : QStringLiteral("uv"));
    }
}

QStringList preferredPackageCommand(const QString& python, const QStringList& arguments, bool hasPip, const QString& uv) {
    return packageCommandFor(savedPackageTool(), python, arguments, hasPip, uv);
}

QStringList parsePyLauncherList(const QString& output) {
    QStringList paths;
    for (const QString& line : output.split(u'\n', Qt::SkipEmptyParts)) {
        // 每行像 " -V:3.12 *        C:\Python312\python.exe"：取最後一段絕對路徑
        // Each line looks like " -V:3.12 *        C:\Python312\python.exe": take the absolute path at the end.
        const qsizetype drive = line.indexOf(QStringLiteral(":\\"));
        if (drive >= 1) {
            // py 只在 Windows 上有，輸出一律是反斜線；明確換掉，不依執行平台的分隔符號
            // py exists only on Windows and always prints backslashes: replace them explicitly, whatever the host.
            paths.append(QDir::cleanPath(line.mid(drive - 1).trimmed().replace(u'\\', u'/')));
        }
    }
    return paths;
}

}  // namespace je
