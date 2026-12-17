#include "core/Packages.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace je {

QList<PackageInfo> parsePackageList(const QByteArray& json) {
    QList<PackageInfo> packages;
    // 前面可能有警告文字：從第一個 [ 開始解析 / Warnings may come first: parse from the first [.
    const qsizetype start = json.indexOf('[');
    if (start < 0) {
        return packages;
    }
    for (const QJsonValue& value : QJsonDocument::fromJson(json.mid(start)).array()) {
        const QJsonObject object = value.toObject();
        packages.append({object.value("name").toString(), object.value("version").toString()});
    }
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

QStringList parsePyLauncherList(const QString& output) {
    QStringList paths;
    for (const QString& line : output.split(u'\n', Qt::SkipEmptyParts)) {
        // 每行像 " -V:3.12 *        C:\Python312\python.exe"：取最後一段絕對路徑
        // Each line looks like " -V:3.12 *        C:\Python312\python.exe": take the absolute path at the end.
        const qsizetype drive = line.indexOf(QStringLiteral(":\\"));
        if (drive >= 1) {
            paths.append(QDir::cleanPath(line.mid(drive - 1).trimmed()));
        }
    }
    return paths;
}

}  // namespace je
