#pragma once

#include "core/PluginFiles.h"
#include "core/PluginMarketplace.h"

#include <QHash>

#include <functional>
#include <variant>

namespace je {

struct PluginStartup {
    QString locale;
    QHash<QString, QString> translations;
};

void discoverPlugins(QObject* owner, std::function<void(PluginStartup)> done);
QString pluginCommandTitle(const QString& pluginId, const QString& title);

struct PluginPreferences {
    QHash<QString, bool> enabled;
    QHash<QString, QHash<QString, QString>> settings;
};

struct MarketplaceChange {
    enum class Action { Install, Remove };
    Action action;
    QString repository;
    QList<MarketplaceEntry> entries;
};

using PluginChange = std::variant<PluginInstallPlan, MarketplaceChange, PluginPreferences>;

struct PluginReport {
    QStringList changed;
    QStringList failures;
    bool cancelled = false;
};

using PluginProbe = std::function<void(const std::optional<PluginInstallPlan>& plan, const QString& error)>;

void inspectPluginFolder(QObject* owner, const QString& source, PluginProbe done);
void inspectTextMate(QObject* owner, const QString& source, PluginProbe done);

/// 已確認的變更屬於應用程式，設定頁關閉時只移除該頁的回呼。
/// Confirmed changes belong to the application. Closing Settings drops only its callback.
void runPluginChange(QObject* observer, PluginChange change, std::function<void(const PluginReport&)> done = {});

}  // namespace je
