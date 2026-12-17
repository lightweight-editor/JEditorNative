#include "ui/SnippetController.h"

#include "core/BackgroundTasks.h"
#include "core/LspTypes.h"
#include "core/PluginFiles.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "ui/PluginCommands.h"

#include <QCoreApplication>
#include <QDir>
#include <QFutureWatcher>
#include <QPointer>
#include <QTimer>
#include <QtConcurrentRun>

namespace je {

SnippetLibrary& SnippetLibrary::instance() {
    static QPointer<SnippetLibrary> library;
    if (!library) {
        library = new SnippetLibrary();
    }
    return *library;
}

QString SnippetLibrary::userFile() {
    return QDir(configDirectory()).filePath(QStringLiteral("snippets.json"));
}

SnippetLibrary::SnippetLibrary() : QObject(qApp), userKey_(pathKey(userFile())) {
    connect(&PluginEvents::instance(), &PluginEvents::pluginsChanged, this, &SnippetLibrary::reload);
    reload();
}

void SnippetLibrary::documentSaved(const QString& path) {
    if (pathKey(path) == userKey_) {
        reload();
    }
}

void SnippetLibrary::reload() {
    if (cancel_) {
        cancel_->store(true);
    }
    // 發布新快照前只能用內建範本，避免插入剛停用的外掛內容。
    // Keep built-ins usable during refresh, and drop disabled plugins immediately.
    catalog_ = SnippetCatalog();
    emit invalidated();
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    cancel_ = cancel;
    auto* watcher = new QFutureWatcher<SnippetCatalog>(this);
    connect(watcher, &QObject::destroyed, [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel] {
        watcher->deleteLater();
        if (cancel_ == cancel && !cancel->load()) {
            cancel_.reset();
            catalog_ = watcher->future().takeResult();
            emit changed();
        }
    });
    constexpr int kReportDelayMs = 250;
    QTimer::singleShot(kReportDelayMs, watcher, [watcher, cancel] {
        if (!watcher->isFinished() && !cancel->load()) {
            BackgroundTasks::instance().start(watcher, tr("Reading live templates…"), [cancel] { cancel->store(true); });
        }
    });
    watcher->setFuture(QtConcurrent::run(pluginFilePool(), [sources = PluginRegistry::instance().snippets(),
                                                          path = userFile(), cancel] {
        return SnippetCatalog::load(sources, path, *cancel);
    }));
}

}  // namespace je
