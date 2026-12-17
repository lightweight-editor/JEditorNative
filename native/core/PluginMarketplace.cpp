#include "core/PluginMarketplace.h"

#include "core/PluginRegistry.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>

namespace je {

namespace {

constexpr int kStopWaitMs = 2000;
constexpr char kManifestName[] = "plugin.json";

bool isSafeRelativePath(const QString& path) {
    if (path.isEmpty() || QDir::isAbsolutePath(path) || path.contains(u'\\') || path.contains(u':')) {
        return false;
    }
    const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
    return !parts.isEmpty() && !parts.contains(QStringLiteral("..")) && !parts.contains(QStringLiteral("."));
}

bool copyFolder(const QString& source, const QString& target, QString* error) {
    if (!QDir().mkpath(target)) {
        *error = QStringLiteral("cannot create %1").arg(target);
        return false;
    }
    QDirIterator it(source, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        const QString relative = QDir(source).relativeFilePath(file);
        if (relative.startsWith(QStringLiteral(".git/")) || it.fileInfo().isSymLink()) {
            continue;
        }
        const QString destination = QDir(target).filePath(relative);
        QDir().mkpath(QFileInfo(destination).absolutePath());
        if (!QFile::copy(file, destination)) {
            *error = QStringLiteral("cannot copy %1").arg(relative);
            return false;
        }
    }
    return true;
}

// 快取的 origin 網址：直接讀 .git/config，不必為此多開一個 git 行程（也不會卡住畫面）
// The cache's origin URL, read straight from .git/config: no extra git process, nothing blocks.
QString cachedRemoteUrl(const QString& cacheDir) {
    QFile config(QDir(cacheDir).filePath(QStringLiteral(".git/config")));
    if (!config.open(QIODevice::ReadOnly)) {
        return {};
    }
    bool inOrigin = false;
    for (const QString& raw : QString::fromUtf8(config.readAll()).split(u'\n')) {
        const QString line = raw.trimmed();
        if (line.startsWith(u'[')) {
            inOrigin = line == QStringLiteral("[remote \"origin\"]");
        } else if (inOrigin && line.startsWith(QStringLiteral("url"))) {
            return line.section(u'=', 1).trimmed();
        }
    }
    return {};
}

}  // namespace

std::optional<QList<MarketplaceEntry>> parseMarketplaceIndex(const QByteArray& json, QString* error) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (!document.isObject() || !document.object().value("plugins").isArray()) {
        *error = parseError.error != QJsonParseError::NoError ? parseError.errorString()
                                                              : QStringLiteral("index.json has no plugins array");
        return std::nullopt;
    }
    QList<MarketplaceEntry> entries;
    for (const QJsonValue& value : document.object().value("plugins").toArray()) {
        const QJsonObject object = value.toObject();
        MarketplaceEntry entry;
        entry.id = object.value("id").toString().trimmed();
        entry.path = object.value("path").toString().trimmed();
        if (entry.id.isEmpty() || !isSafeRelativePath(entry.path)) {
            continue;
        }
        entry.name = object.value("name").toString(entry.id);
        entry.version = object.value("version").toString();
        entry.description = object.value("description").toString();
        for (const QJsonValue& tag : object.value("tags").toArray()) {
            entry.tags.append(tag.toString());
        }
        entries.append(entry);
    }
    return entries;
}

int compareVersions(const QString& left, const QString& right) {
    static const QRegularExpression split(QStringLiteral(R"(^([0-9.]*)(.*)$)"));
    const QRegularExpressionMatch a = split.match(left.trimmed());
    const QRegularExpressionMatch b = split.match(right.trimmed());
    const QStringList numbersA = a.captured(1).split(u'.', Qt::SkipEmptyParts);
    const QStringList numbersB = b.captured(1).split(u'.', Qt::SkipEmptyParts);
    for (qsizetype i = 0; i < std::max(numbersA.size(), numbersB.size()); ++i) {
        const int partA = numbersA.value(i).toInt();
        const int partB = numbersB.value(i).toInt();
        if (partA != partB) {
            return partA < partB ? -1 : 1;
        }
    }
    // 數字相同時，沒有尾碼的（正式版）比有尾碼的（如 -beta）新
    // With equal numbers, no suffix (a release) is newer than a suffix such as -beta.
    const QString suffixA = a.captured(2);
    const QString suffixB = b.captured(2);
    if (suffixA.isEmpty() != suffixB.isEmpty()) {
        return suffixA.isEmpty() ? 1 : -1;
    }
    return QString::compare(suffixA, suffixB);
}

bool installPluginFolder(const QString& source, const QString& pluginsDir, const QString& expectedId, QString* error) {
    QFile manifest(QDir(source).filePath(QLatin1StringView(kManifestName)));
    if (!manifest.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1 has no plugin.json").arg(source);
        return false;
    }
    const std::optional<PluginInfo> info = parsePluginManifest(manifest.readAll(), source, false, error);
    if (!info) {
        return false;
    }
    if (info->id != expectedId) {
        *error = QStringLiteral("plugin.json says '%1', the index says '%2'").arg(info->id, expectedId);
        return false;
    }
    // 先複製到暫存名稱，成功才換掉舊的 / Copy under a temporary name first and swap only on success.
    const QString target = QDir(pluginsDir).filePath(expectedId);
    const QString staging = QDir(pluginsDir).filePath(u'.' + expectedId + QStringLiteral(".installing"));
    QDir(staging).removeRecursively();
    if (!copyFolder(source, staging, error)) {
        QDir(staging).removeRecursively();
        return false;
    }
    QDir(target).removeRecursively();
    if (!QDir().rename(staging, target)) {
        *error = QStringLiteral("cannot move the plugin into %1").arg(target);
        QDir(staging).removeRecursively();
        return false;
    }
    return true;
}

bool removeInstalledPlugin(const QString& pluginsDir, const QString& id, QString* error) {
    if (id.isEmpty() || id.contains(u'/') || id.contains(u'\\') || id.startsWith(u'.')) {
        *error = QStringLiteral("invalid plugin id '%1'").arg(id);
        return false;
    }
    QDir target(QDir(pluginsDir).filePath(id));
    if (!target.exists()) {
        return true;
    }
    if (!target.removeRecursively()) {
        *error = QStringLiteral("cannot delete %1").arg(target.absolutePath());
        return false;
    }
    return true;
}

PluginRepositorySync::PluginRepositorySync(QObject* parent) : QObject(parent) {}

PluginRepositorySync::~PluginRepositorySync() {
    if (process_ != nullptr) {
        process_->disconnect(this);
        process_->kill();
        process_->waitForFinished(kStopWaitMs);
    }
}

bool PluginRepositorySync::isRunning() const {
    return process_ != nullptr;
}

void PluginRepositorySync::sync(const QString& git, const QString& url, const QString& cacheDir) {
    if (isRunning()) {
        return;
    }
    git_ = git;
    url_ = url;
    cacheDir_ = cacheDir;
    steps_.clear();
    output_.clear();
    // 快取指向同一個倉庫就只抓最新一層再重設；否則整個重新淺層複製
    // When the cache points at the same repository, fetch the newest commit and reset; otherwise
    // clone again, shallowly.
    const bool sameRemote = cachedRemoteUrl(cacheDir) == url;
    if (sameRemote) {
        steps_ = {{QStringLiteral("-C"), cacheDir, QStringLiteral("fetch"), QStringLiteral("--depth"), QStringLiteral("1"), QStringLiteral("origin")},
                  {QStringLiteral("-C"), cacheDir, QStringLiteral("reset"), QStringLiteral("--hard"), QStringLiteral("FETCH_HEAD")}};
    } else {
        QDir(cacheDir).removeRecursively();
        QDir().mkpath(QFileInfo(cacheDir).absolutePath());
        steps_ = {{QStringLiteral("clone"), QStringLiteral("--depth"), QStringLiteral("1"), QStringLiteral("--quiet"), url, cacheDir}};
    }
    runStep();
}

void PluginRepositorySync::runStep() {
    if (steps_.isEmpty()) {
        emit finished(true, output_.trimmed());
        return;
    }
    const QStringList arguments = steps_.takeFirst();
    process_ = new QProcess(this);
    process_->setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // 缺認證時直接失敗，不在背景等輸入 / Fail at once when credentials are missing instead of waiting for input.
    environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    process_->setProcessEnvironment(environment);
    connect(process_, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status) {
        output_ += QString::fromUtf8(process_->readAll());
        process_->deleteLater();
        process_ = nullptr;
        if (status != QProcess::NormalExit || exitCode != 0) {
            fail(output_.trimmed());
            return;
        }
        runStep();
    });
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            const QString message = QStringLiteral("could not start git: %1").arg(process_->errorString());
            process_->deleteLater();
            process_ = nullptr;
            fail(message);
        }
    });
    process_->start(git_, arguments);
}

void PluginRepositorySync::fail(const QString& message) {
    steps_.clear();
    emit finished(false, message.isEmpty() ? QStringLiteral("git failed") : message);
}

}  // namespace je
