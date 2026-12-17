#include "core/PluginMarketplace.h"

#include "core/BackgroundTasks.h"
#include "core/PluginFiles.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QUrl>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kPollMs = 75;
constexpr int kTimeoutMs = 120000;
constexpr int kMaxIndexEntries = 2000;
constexpr qint64 kMaxIndexBytes = 2 * 1024 * 1024;

struct RepositoryResult {
    QList<MarketplaceEntry> entries;
    QString error;
};

bool cloneRepository(const QString& git, const QString& url, const QString& target,
                     const std::atomic_bool& cancel, QString* error) {
    QProcess process;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    environment.insert(QStringLiteral("GCM_INTERACTIVE"), QStringLiteral("Never"));
    environment.insert(QStringLiteral("GIT_ALLOW_PROTOCOL"), QStringLiteral("file:http:https:ssh:git"));
    process.setProcessEnvironment(environment);
    // Git 的錯誤輸出可能包含認證資訊，避免寫進紀錄或顯示在狀態欄。
    // Git diagnostics can include credentials. Keep them out of the log and status area.
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(git, {"clone", "--depth", "1", "--quiet", "--", url, target});
    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning && !cancel.load() && timer.elapsed() < kTimeoutMs) {
        process.waitForFinished(kPollMs);
    }
    if (process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished();
        *error = cancel.load() ? QStringLiteral("cancelled") : QStringLiteral("git timed out");
        return false;
    }
    if (process.error() == QProcess::FailedToStart || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        *error = QStringLiteral("git clone failed (exit %1)").arg(process.exitCode());
        return false;
    }
    return true;
}

RepositoryResult fetchRepository(const QString& git, const QString& url, const QString& cacheDir,
                                 const std::atomic_bool& cancel) {
    const QFileInfo cache(cacheDir);
    const QDir parent(cache.absolutePath());
    if (cacheDir.isEmpty() || cache.isRoot() || pluginLink(cache) || !validPluginRepository(url)
        || !QDir().mkpath(parent.absolutePath())) {
        return {{}, QStringLiteral("invalid repository or cache folder")};
    }
    if (cancel.load()) {
        return {{}, QStringLiteral("cancelled")};
    }
    QTemporaryDir transaction(parent.filePath(QStringLiteral(".marketplace-XXXXXX")));
    if (!transaction.isValid()) {
        return {{}, transaction.errorString()};
    }
    const QString staged = transaction.filePath(QStringLiteral("new"));
    QString error;
    if (!cloneRepository(git, url, staged, cancel, &error) || !checkPluginTree(staged, cancel, &error)) {
        return {{}, error};
    }
    const auto json = readPluginFile(QDir(staged).filePath(QStringLiteral("index.json")), kMaxIndexBytes, &error);
    auto entries = parseMarketplaceIndex(json, &error);
    if (!entries) {
        return {{}, error};
    }
    if (cache.exists() && !QDir(cacheDir).isEmpty()
        && (!QFileInfo::exists(QDir(cacheDir).filePath(QStringLiteral(".git/HEAD")))
            || !QFileInfo::exists(QDir(cacheDir).filePath(QStringLiteral("index.json")))
            || !checkPluginTree(cacheDir, cancel, &error))) {
        return {{}, QStringLiteral("unexpected cache contents")};
    }
    if (cancel.load() || !replacePluginTree(transaction, cacheDir, &error)) {
        return {{}, cancel.load() ? QStringLiteral("cancelled") : error};
    }
    return {std::move(*entries), {}};
}

}  // namespace

bool validPluginRepository(const QString& url) {
    if (url.isEmpty() || url.startsWith(u'-') || url.contains(QChar::Null) || url.contains(u'\n') || url.contains(u'\r')) {
        return false;
    }
    const QUrl parsed(url);
    if (parsed.scheme() == QStringLiteral("https") || parsed.scheme() == QStringLiteral("http")) {
        return parsed.isValid() && parsed.userInfo().isEmpty() && !parsed.hasQuery() && !parsed.hasFragment();
    }
    return parsed.password().isEmpty() && !parsed.hasQuery() && !parsed.hasFragment();
}

std::optional<QList<MarketplaceEntry>> parseMarketplaceIndex(const QByteArray& json, QString* error) {
    if (json.size() > kMaxIndexBytes) {
        *error = QStringLiteral("index.json exceeds the size limit");
        return std::nullopt;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (!document.isObject() || !document.object().value("plugins").isArray()) {
        *error = parseError.error != QJsonParseError::NoError ? parseError.errorString()
                                                              : QStringLiteral("index.json has no plugins array");
        return std::nullopt;
    }
    if (document.object().value("plugins").toArray().size() > kMaxIndexEntries) {
        *error = QStringLiteral("index.json exceeds the entry limit");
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
    cancel();
}

bool PluginRepositorySync::isRunning() const {
    return cancel_ != nullptr;
}

void PluginRepositorySync::cancel() {
    if (cancel_) {
        cancel_->store(true);
    }
}

void PluginRepositorySync::sync(const QString& git, const QString& url, const QString& cacheDir) {
    if (isRunning()) {
        return;
    }
    auto* watcher = new QFutureWatcher<RepositoryResult>(this);
    const auto token = cancel_ = std::make_shared<std::atomic_bool>(false);
    BackgroundTasks::instance().watch(watcher, tr("Refreshing plugin repository…"), [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        auto result = watcher->future().takeResult();
        entries_ = std::move(result.entries);
        cancel_.reset();
        emit finished(result.error.isEmpty(), result.error);
    });
    watcher->setFuture(QtConcurrent::run(pluginFilePool(), [git, url, cacheDir, token] {
        return fetchRepository(git, url, cacheDir, *token);
    }));
}

}  // namespace je
