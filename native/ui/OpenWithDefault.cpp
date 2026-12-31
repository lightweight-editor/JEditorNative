#include "ui/OpenWithDefault.h"

#include "core/LanguageRegistry.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"
#include "ui/ExplorerMenu.h"
#include "ui/FileAssociations.h"
#include "ui/NotificationCenter.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrentRun>

namespace je::open_with {

namespace {

// 讓視窗先出現 / Lets the window appear first.
constexpr int kAfterStartMs = 3000;
constexpr char kGroup[] = QT_TRANSLATE_NOOP("je::NotificationCenter", "File types");

QString tr(const char* text) {
    return QCoreApplication::translate("OpenWithDefault", text);
}

QThreadPool* registryPool() {
    static QThreadPool* pool = createWorkerPool(1, QThread::LowPriority);
    return pool;
}

void turnOff() {
    setWanted(false);
    FileAssociations(QCoreApplication::applicationFilePath()).disable();
}

void announce(QObject* window) {
    const auto chooseDefaults = [] { QDesktopServices::openUrl(FileAssociations::defaultAppsPage()); };
    NotificationCenter::post(window, {.group = QLatin1StringView(kGroup),
                                      .title = tr("JEditor Native is now listed under “Open with”"),
                                      .content = tr("Files without a default app may open in it on a double-click. "
                                                    "You can change this in Settings › General."),
                                      .actions = {{tr("Choose Default Apps…"), chooseDefaults}, {tr("Turn Off"), turnOff}},
                                      .sticky = true});
}

void registerInBackground(QObject* window) {
    const FileAssociations associations(QCoreApplication::applicationFilePath());
    auto* watcher = new QFutureWatcher<bool>(window);
    QObject::connect(watcher, &QFutureWatcherBase::finished, window, [window, watcher] {
        watcher->deleteLater();
        if (watcher->result()) {
            announce(window);
        }
    });
    // 語言清單和翻譯只在介面執行緒讀 / The languages and the translation are read on the UI thread only.
    const QStringList extensions = openableExtensions(LanguageRegistry::instance().languages());
    const QString description = FileAssociations::description();
    watcher->setFuture(QtConcurrent::run(registryPool(), [associations, extensions, description] {
        return registerIfNeeded(associations, extensions, description);
    }));
}

}  // namespace

bool isWanted() {
    return openSettings()->value(settings_keys::kOpenWith, true).toBool();
}

void setWanted(bool wanted) {
    openSettings()->setValue(settings_keys::kOpenWith, wanted);
}

bool registerIfNeeded(const FileAssociations& associations, const QStringList& extensions, const QString& description) {
    const bool isListed = associations.isEnabled();
    if (isListed ? associations.extensions() == extensions : associations.belongsToAnotherCopy()) {
        return false;
    }
    return associations.enable(extensions, description) && !isListed;
}

void start(QObject* window) {
    // 從原始碼執行時程式是 python.exe，不能登記 / Run from source the program is python.exe, which must not be registered.
    if (!ExplorerMenu(QCoreApplication::applicationFilePath()).isAvailable() || !isWanted()) {
        return;
    }
    QTimer::singleShot(kAfterStartMs, window, [window] {
        if (isWanted()) {
            registerInBackground(window);
        }
    });
}

}  // namespace je::open_with
