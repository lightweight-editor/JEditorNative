#include "ui/UpdateChecker.h"

#include "core/ProcessCleanup.h"
#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "ui/NotificationCenter.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QFutureWatcher>
#include <QProcess>
#include <QTimer>
#include <QtConcurrentRun>

#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kStartDelayMs = 15000;
constexpr qint64 kCheckIntervalSeconds = 24 * 60 * 60;
constexpr char kGroup[] = QT_TRANSLATE_NOOP("je::NotificationCenter", "Updates");

}  // namespace

UpdateChecker::UpdateChecker(QString currentVersion, QObject* parent, QStringList curlCommand)
    : QObject(parent), currentVersion_(std::move(currentVersion)), curl_(std::move(curlCommand)) {}

UpdateChecker::~UpdateChecker() {
    if (process_ != nullptr) {
        retireProcess(process_, this);
    }
}

bool UpdateChecker::isDue() const {
    const std::unique_ptr<QSettings> settings = openSettings();
    if (!isReleaseVersion(currentVersion_) || !settings->value(QLatin1StringView(kEnabledKey), true).toBool()) {
        return false;
    }
    const QDateTime last = settings->value(QLatin1StringView(kLastCheckKey)).toDateTime();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    // 時鐘往回調過時也重新檢查 / A clock that was set back counts as due as well.
    return !last.isValid() || last > now || last.secsTo(now) >= kCheckIntervalSeconds;
}

void UpdateChecker::scheduleAutomaticCheck() {
    if (isDue()) {
        QTimer::singleShot(kStartDelayMs, this, [this] {
            if (isDue()) {
                start(Mode::Automatic);
            }
        });
    }
}

void UpdateChecker::checkNow() {
    start(Mode::Explicit);
}

void UpdateChecker::start(Mode mode) {
    if (running_) {
        // 自動檢查進行中時使用者自己按了檢查：這次的結果要說出來 / A check the user asks for meanwhile makes this one report.
        mode_ = mode == Mode::Explicit ? mode : mode_;
        return;
    }
    running_ = true;
    mode_ = mode;
    if (!curl_.isEmpty()) {
        launch(curl_);
        return;
    }
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (const QString curl = watcher->result(); !curl.isEmpty()) {
            launch({curl});
        } else {
            running_ = false;
            report(tr("curl was not found, so the check could not run."), true);
        }
    });
    watcher->setFuture(QtConcurrent::run(&findSystemCurl, QString()));
}

void UpdateChecker::launch(const QStringList& command) {
    process_ = new QProcess(this);
    QProcess* process = process_;
    const auto done = [this, process](bool success) {
        if (process_ != process) {
            return;
        }
        process_ = nullptr;
        process->deleteLater();
        running_ = false;
        const QByteArray body = process->readAllStandardOutput();
        const auto release = success && body.size() <= updateCheckMaxBytes() ? parseLatestRelease(body) : std::nullopt;
        if (release) {
            openSettings()->setValue(QLatin1StringView(kLastCheckKey), QDateTime::currentDateTimeUtc());
        }
        finish(release);
    };
    connect(process, &QProcess::finished, this, [done](int exitCode, QProcess::ExitStatus status) {
        done(status == QProcess::NormalExit && exitCode == 0);
    });
    connect(process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done(false);
        }
    });
    process->start(command.first(), command.mid(1) + updateCheckArguments());
}

void UpdateChecker::finish(const std::optional<ReleaseInfo>& release) {
    if (!release) {
        report(tr("The latest version could not be read from GitHub."), true);
        return;
    }
    const QString version = release->version;
    if (!isNewerVersion(version, currentVersion_)) {
        report(tr("JEditor Native %1 is the latest version.").arg(currentVersion_), false);
        return;
    }
    if (mode_ == Mode::Automatic && openSettings()->value(QLatin1StringView(kSkippedKey)).toString() == version) {
        return;
    }
    NotificationCenter::post(this, {.group = QString::fromLatin1(kGroup),
                                    .title = tr("JEditor Native %1 is available").arg(version),
                                    .content = tr("You have version %1.").arg(currentVersion_),
                                    .actions = {{tr("Download"), [page = release->page] { QDesktopServices::openUrl(page); }},
                                                {tr("Skip This Version"), [version] {
                                                     openSettings()->setValue(QLatin1StringView(kSkippedKey), version);
                                                 }}},
                                    .sticky = true});
}

// 自動檢查沒有新版或失敗時不打擾使用者 / An automatic check stays silent when there is nothing new or it failed.
void UpdateChecker::report(const QString& text, bool failed) {
    if (mode_ == Mode::Explicit) {
        NotificationCenter::post(this, {.group = QString::fromLatin1(kGroup),
                                        .type = failed ? NotificationType::Warning : NotificationType::Information,
                                        .title = tr("Check for Updates"),
                                        .content = text});
    }
}

}  // namespace je
