#include "ui/PluginJobs.h"

#include "core/BackgroundTasks.h"
#include "core/JsonTranslator.h"
#include "core/LanguageRegistry.h"
#include "core/Settings.h"
#include "core/PluginRegistry.h"
#include "syntax/RuleHighlighter.h"
#include "syntax/TextMateImport.h"
#include "ui/PluginCommands.h"
#include "ui/SettingsDialog.h"
#include "ui/Theme.h"

#include <QCoreApplication>
#include <QFutureWatcher>
#include <QJsonObject>
#include <QPointer>
#include <QLocale>
#include <QSet>
#include <QThreadPool>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr qint64 kMaxTranslationBytes = 2 * 1024 * 1024;
constexpr qint64 kMaxTranslationTotal = 8 * 1024 * 1024;
using CommandTitles = QHash<QString, QHash<QString, QString>>;

CommandTitles& currentTitles() {
    static CommandTitles titles;
    return titles;
}

struct StartupResult {
    PluginStartup startup;
    AppearanceCatalog appearance;
    CommandTitles titles;
};

QString preferredLocale() {
    const auto configured = openSettings()->value(QLatin1StringView(kInterfaceLanguageKey)).toString();
    return resolveInterfaceLocale(configured, QLocale::system().name());
}

CommandTitles loadTranslations(const PluginRegistry& registry, const QString& locale, JsonTranslator* application) {
    CommandTitles titles;
    qint64 remaining = kMaxTranslationTotal;
    for (const auto& plugin : registry.plugins()) {
        if (!plugin.enabled || (!application && plugin.commands.isEmpty())) {
            continue;
        }
        JsonTranslator translator;
        for (const auto& table : plugin.translations) {
            if (table.locale == locale && remaining > 0) {
                const auto bytes = readPluginFile(table.file, std::min(kMaxTranslationBytes, remaining), nullptr);
                remaining -= bytes.size();
                translator.loadJson(bytes);
            }
        }
        if (application) {
            application->append(translator.table());
        }
        if (!translator.isEmpty()) {
            for (const auto& command : plugin.commands) {
                titles[plugin.id].insert(command.title, translator.table().value(command.title, command.title));
            }
        }
    }
    return titles;
}

struct ProbeResult {
    std::optional<PluginInstallPlan> plan;
    QString error;
};

struct Update {
    PluginReport report;
    QSet<QString> touched;
    PluginRegistry plugins;
    LanguageRegistry languages;
    AppearanceCatalog appearance;
    CommandTitles titles;
};

bool hasLanguageChange(const PluginRegistry& registry, const QSet<QString>& touched) {
    for (const auto& id : touched) {
        const auto* plugin = registry.plugin(id);
        if (!plugin) {
            continue;
        }
        if (!plugin->primaryLanguageServers.isEmpty() || !plugin->languageServers.isEmpty()) {
            return true;
        }
        for (const auto& item : plugin->languages) {
            const auto language = item.toObject();
            if (language.value("textMate").toString().isEmpty() || !language.value("servers").toArray().isEmpty()) {
                return true;
            }
        }
    }
    return false;
}

void publish(Update& update) {
    auto& plugins = PluginRegistry::instance();
    const bool languagesChanged = hasLanguageChange(plugins, update.touched)
        || hasLanguageChange(update.plugins, update.touched);
    plugins = std::move(update.plugins);
    LanguageRegistry::instance() = std::move(update.languages);
    HighlightRules::clearCache();
    currentTitles() = std::move(update.titles);
    ThemeManager::instance().replaceCatalog(std::move(update.appearance));
    emit PluginEvents::instance().pluginsChanged(languagesChanged);
}

void applyPreferences(const PluginPreferences& preferences, Update& update) {
    auto disabled = PluginRegistry::disabledIds();
    for (auto it = preferences.enabled.cbegin(); it != preferences.enabled.cend(); ++it) {
        const auto& id = it.key();
        const bool wasEnabled = !disabled.contains(id);
        if (it.value() == wasEnabled) {
            continue;
        }
        if (it.value()) {
            disabled.removeAll(id);
        } else {
            disabled.append(id);
        }
        update.touched.insert(id);
    }
    PluginRegistry::setDisabledIds(disabled);
    for (auto it = preferences.settings.cbegin(); it != preferences.settings.cend(); ++it) {
        for (auto field = it->cbegin(); field != it->cend(); ++field) {
            PluginRegistry::setSettingValue(it.key(), field.key(), field.value());
        }
    }
}

bool applyEntry(const MarketplaceChange& change, const MarketplaceEntry& entry, const QString& plugins,
                const std::atomic_bool& cancel, QString* error) {
    if (!validPluginId(entry.id)) {
        *error = QStringLiteral("invalid plugin id");
        return false;
    }
    if (change.action == MarketplaceChange::Action::Remove) {
        return removePlugin(plugins, entry.id, cancel, error);
    }
    const auto source = pluginChild(change.repository, entry.path);
    const auto plan = planPluginInstall(source, plugins, entry.id, error);
    return plan && installPlugin(*plan, cancel, error);
}

void applyMarketplace(QPromise<Update>& progress, const MarketplaceChange& change, Update& update,
                      const std::atomic_bool& cancel) {
    const auto plugins = PluginRegistry::userPluginDirectory();
    progress.setProgressRange(0, static_cast<int>(change.entries.size()));
    int completed = 0;
    for (const auto& entry : change.entries) {
        if (cancel.load()) {
            break;
        }
        QString error;
        if (applyEntry(change, entry, plugins, cancel, &error)) {
            update.touched.insert(entry.id);
            update.report.changed.append(entry.name);
        } else if (!cancel.load()) {
            update.report.failures.append(QStringLiteral("%1: %2").arg(entry.name, error));
        }
        progress.setProgressValue(++completed);
    }
}

void updatePlugins(QPromise<Update>& progress, const PluginChange& change, const std::atomic_bool& cancel) {
    Update update;
    if (!cancel.load()) {
        if (const auto* preferences = std::get_if<PluginPreferences>(&change)) {
            applyPreferences(*preferences, update);
        } else if (const auto* batch = std::get_if<MarketplaceChange>(&change)) {
            applyMarketplace(progress, *batch, update, cancel);
        } else {
            const auto& plan = std::get<PluginInstallPlan>(change);
            QString error;
            if (installPlugin(plan, cancel, &error)) {
                update.touched.insert(plan.id);
                update.report.changed.append(plan.name);
            } else if (!cancel.load()) {
                update.report.failures.append(error);
            }
        }
    }
    // 取消不復原已提交的外掛。仍須載入完成的部分，讓畫面與磁碟保持一致。
    // A stop keeps committed plugins. Publish those changes even if the rest of the batch was cancelled.
    if (!update.touched.isEmpty()) {
        update.plugins.reload();
        update.languages.rebuild(update.plugins.plugins());
        update.appearance = loadAppearance(update.plugins, ThemeManager::userSchemeDirectory());
        update.titles = loadTranslations(update.plugins, preferredLocale(), nullptr);
    }
    update.report.cancelled = cancel.load();
    progress.addResult(std::move(update));
}

}  // namespace

void discoverPlugins(QObject* owner, std::function<void(PluginStartup)> done) {
    auto* watcher = new QFutureWatcher<StartupResult>(owner);
    QObject::connect(watcher, &QFutureWatcherBase::finished, owner, [watcher, done = std::move(done)] {
        auto result = watcher->future().takeResult();
        watcher->deleteLater();
        currentTitles() = std::move(result.titles);
        ThemeManager::instance().replaceCatalog(std::move(result.appearance));
        done(std::move(result.startup));
    });
    watcher->setFuture(QtConcurrent::run(pluginFilePool(), [] {
        // 建立第一個視窗前先完成語言與外掛表，避免開啟的第一份文件短暫套用錯誤設定。
        // Complete discovery before constructing the window so the first tab sees the selected languages.
        const auto& registry = PluginRegistry::instance();
        LanguageRegistry::instance();
        StartupResult result;
        result.appearance = loadAppearance(registry, ThemeManager::userSchemeDirectory());
        result.startup.locale = preferredLocale();
        JsonTranslator translator;
        if (result.startup.locale != QStringLiteral("en")) {
            translator.loadFile(QStringLiteral(":/i18n/%1.json").arg(result.startup.locale));
        }
        result.titles = loadTranslations(registry, result.startup.locale, &translator);
        result.startup.translations = translator.table();
        return result;
    }));
}

QString pluginCommandTitle(const QString& pluginId, const QString& title) {
    return currentTitles().value(pluginId).value(title, title);
}

namespace {

enum class SourceKind { Manifest, TextMate };

void inspectSource(QObject* owner, const QString& source, SourceKind kind, PluginProbe done) {
    auto* watcher = new QFutureWatcher<ProbeResult>(owner);
    const auto token = std::make_shared<std::atomic_bool>(false);
    const auto title = kind == SourceKind::TextMate ? QObject::tr("Reading TextMate grammars…")
                                                    : QObject::tr("Reading plugin manifest…");
    BackgroundTasks::instance().watch(watcher, title, [token] { token->store(true); });
    QObject::connect(watcher, &QObject::destroyed, [token] { token->store(true); });
    QObject::connect(watcher, &QFutureWatcherBase::finished, owner, [done = std::move(done), watcher, token] {
        watcher->deleteLater();
        if (!token->load()) {
            const auto result = watcher->future().takeResult();
            done(result.plan, result.error);
        }
    });
    watcher->setFuture(QtConcurrent::run(pluginFilePool(), [source, token, kind] {
        ProbeResult result;
        if (!token->load()) {
            const auto directory = PluginRegistry::userPluginDirectory();
            result.plan = kind == SourceKind::TextMate ? planTextMateInstall(source, directory, *token, &result.error)
                                                       : planPluginInstall(source, directory, {}, &result.error);
        }
        return result;
    }));
}

}  // namespace

void inspectPluginFolder(QObject* owner, const QString& source, PluginProbe done) {
    inspectSource(owner, source, SourceKind::Manifest, std::move(done));
}

void inspectTextMate(QObject* owner, const QString& source, PluginProbe done) {
    inspectSource(owner, source, SourceKind::TextMate, std::move(done));
}

void runPluginChange(QObject* observer, PluginChange change, std::function<void(const PluginReport&)> done) {
    auto* watcher = new QFutureWatcher<Update>(QCoreApplication::instance());
    const auto token = std::make_shared<std::atomic_bool>(false);
    const QString title = std::holds_alternative<PluginPreferences>(change) ? QObject::tr("Reloading plugins…")
                                                                            : QObject::tr("Updating plugins…");
    BackgroundTasks::instance().watch(watcher, title, [token] { token->store(true); });
    QObject::connect(watcher, &QObject::destroyed, [token] { token->store(true); });
    QObject::connect(watcher, &QFutureWatcherBase::finished, watcher,
                     [observer = QPointer<QObject>(observer), done = std::move(done), watcher] {
        auto update = watcher->future().takeResult();
        watcher->deleteLater();
        if (!update.touched.isEmpty()) {
            publish(update);
        }
        if (observer && done) {
            done(update.report);
        }
    });
    watcher->setFuture(QtConcurrent::run(pluginFilePool(), [change = std::move(change), token](QPromise<Update>& progress) {
        updatePlugins(progress, change, *token);
    }));
}

}  // namespace je
