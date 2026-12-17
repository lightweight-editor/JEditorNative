#include "core/PluginMarketplace.h"

#include "core/ProcessCleanup.h"

#include "core/PluginFiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>

namespace je {

namespace {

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
        if (!validPluginId(entry.id) || !validPluginPath(entry.path)) {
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

PluginRepositorySync::PluginRepositorySync(QObject* parent) : QObject(parent) {}

PluginRepositorySync::~PluginRepositorySync() {
    retireProcess(process_, this);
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
