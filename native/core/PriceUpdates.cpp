#include "core/PriceUpdates.h"

#include "core/RemoteJobs.h"
#include "core/Settings.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QSaveFile>

namespace je {

namespace {

constexpr char kCatalog[] = "model-prices.json";
constexpr char kLastAttempt[] = "agents/lastPriceAttempt";
constexpr int kRetrySeconds = 60 * 60;
constexpr int kDailySeconds = 24 * kRetrySeconds;
constexpr int kMaxDownloadBytes = 16 * 1024 * 1024;
constexpr int kMaxCacheBytes = 1024 * 1024;
constexpr int kTimeoutMs = 25'000;

struct Cache {
    PriceSnapshot snapshot;
    QDateTime fetched;
};

Cache readCache(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxCacheBytes) {
        return {};
    }
    const QJsonObject root = QJsonDocument::fromJson(file.read(kMaxCacheBytes)).object();
    const auto fetched = QDateTime::fromString(root.value("updated").toString(), Qt::ISODateWithMs);
    const auto prices = ModelPrices::fromModelsDev(QJsonDocument(root.value("catalog").toObject()).toJson(QJsonDocument::Compact));
    if (!prices || !fetched.isValid()) {
        return {};
    }
    return {{*prices, fetched.toLocalTime().date()}, fetched};
}

bool saveCache(const QString& path, const ModelPrices& prices, const QDateTime& fetched) {
    const QJsonObject root{{"updated", fetched.toString(Qt::ISODateWithMs)}, {"catalog", QJsonDocument::fromJson(prices.toJson()).object()}};
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    return bytes.size() <= kMaxCacheBytes && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

QByteArray download(QStringList command) {
    if (command.isEmpty()) {
        const QString curl = findSystemCurl(QDir::currentPath());
        if (curl.isEmpty()) {
            return {};
        }
        command.append(curl);
    }
    const QString program = command.takeFirst();
    command.append({"--disable", "--silent", "--fail", "--proto", "=https", "--compressed", "--connect-timeout", "5", "--max-time", "20",
                    "--max-filesize", QString::number(kMaxDownloadBytes), "https://models.dev/api.json"});
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    QObject::connect(&process, &QProcess::readyReadStandardOutput, &process, [&process] {
        if (process.bytesAvailable() > kMaxDownloadBytes) {
            process.kill();
        }
    });
    process.start(program, command);
    if (!process.waitForFinished(kTimeoutMs)) {
        process.kill();
        process.waitForFinished();
        return {};
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0 || process.bytesAvailable() > kMaxDownloadBytes) {
        return {};
    }
    return process.readAllStandardOutput();
}

bool recent(const QDateTime& then, const QDateTime& now, int interval) {
    return then.isValid() && then <= now && then.secsTo(now) < interval;
}

}  // namespace

bool priceUpdatesEnabled() {
    const bool automatic = qEnvironmentVariableIsEmpty("JEDITOR_AGENT_HOME") && qEnvironmentVariableIntValue("JEDITOR_EXIT_AFTER_MS") <= 0
                           && !qEnvironmentVariableIsSet("JEDITOR_PERF_SCRIPT");
    return openSettings()->value(QLatin1StringView(kUpdatePricesKey), automatic).toBool();
}

PriceSnapshot cachedPrices(const QString& configFolder) {
    return readCache(QDir(configFolder).filePath(QLatin1StringView(kCatalog))).snapshot;
}

PriceSnapshot updatePrices(const QString& configFolder, const QStringList& curlCommand) {
    const QDir directory(configFolder);
    const QString path = directory.filePath(QLatin1StringView(kCatalog));
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const Cache cache = readCache(path);
    if (recent(cache.fetched, now, kDailySeconds) || !priceUpdatesEnabled() || !directory.mkpath(".")) {
        return cache.snapshot;
    }
    QLockFile lock(path + ".lock");
    if (!lock.tryLock()) {
        return cache.snapshot;
    }
    // 另一個視窗可能剛更新完，失敗後也不必每分鐘重試。
    // Another window may have just updated the file. A failed check also waits before retrying.
    const Cache latest = readCache(path);
    auto settings = openSettings();
    if (recent(latest.fetched, now, kDailySeconds) || recent(settings->value(QLatin1StringView(kLastAttempt)).toDateTime(), now, kRetrySeconds)) {
        return latest.snapshot;
    }
    settings->setValue(QLatin1StringView(kLastAttempt), now);
    settings->sync();
    const auto prices = ModelPrices::fromModelsDev(download(curlCommand));
    if (!prices || !priceUpdatesEnabled() || !saveCache(path, *prices, now)) {
        return latest.snapshot;
    }
    return {*prices, now.toLocalTime().date()};
}

}  // namespace je
