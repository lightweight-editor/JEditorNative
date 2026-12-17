#include "core/PluginRegistry.h"

#include "core/PluginFiles.h"
#include "core/Settings.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

// 靜態函式庫裡的資源要明確初始化，且巨集必須在命名空間外呼叫
// Resources in a static library must be initialised explicitly, and the macro must be called
// outside any namespace.
static void initBuiltInPluginResources() {
    Q_INIT_RESOURCE(plugins);
}

namespace je {

namespace {

constexpr char kManifestName[] = "plugin.json";
constexpr char kDisabledKey[] = "plugins/disabled";
constexpr char kPluginFolder[] = "plugins";
constexpr int kMaxFolders = 512;
constexpr qint64 kMaxManifestTotal = 8 * 1024 * 1024;

QList<PluginContribution> readContributions(const QJsonValue& value, const QString& directory) {
    QList<PluginContribution> result;
    for (const QJsonValue& entry : value.toArray()) {
        const QJsonObject object = entry.toObject();
        const QString file = object.value("file").toString();
        if (!validPluginPath(file)) {
            continue;
        }
        result.append({object.value("name").toString(), directory + u'/' + file, object.value("locale").toString(),
                       object.value("language").toString()});
    }
    return result;
}

}  // namespace

std::optional<PluginInfo> parsePluginManifest(const QByteArray& json, const QString& directory, bool builtIn,
                                              QString* error) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (!document.isObject()) {
        if (error != nullptr) {
            *error = parseError.error != QJsonParseError::NoError ? parseError.errorString()
                                                                  : QStringLiteral("plugin.json is not an object");
        }
        return std::nullopt;
    }
    const QJsonObject object = document.object();
    PluginInfo info;
    info.id = object.value("id").toString().trimmed();
    if (!validPluginId(info.id)) {
        if (error != nullptr) {
            *error = QStringLiteral("plugin.json has no valid id");
        }
        return std::nullopt;
    }
    info.name = object.value("name").toString(info.id);
    info.version = object.value("version").toString();
    info.description = object.value("description").toString();
    info.directory = directory;
    info.builtIn = builtIn;
    info.languages = object.value("languages").toArray();
    info.translations = readContributions(object.value("translations"), directory);
    info.colorSchemes = readContributions(object.value("colorSchemes"), directory);
    info.snippets = readContributions(object.value("snippets"), directory);
    info.themes = readContributions(object.value("themes"), directory);
    info.formatVersion = object.value("formatVersion").toInt(1);
    info.commands = parsePluginCommands(object.value("commands").toArray(), info.id, &info.warnings);
    info.formatters = parsePluginFormatters(object.value("formatters").toArray(), info.id, &info.warnings);
    info.fileTemplates = parsePluginFileTemplates(object.value("fileTemplates").toArray(), info.id, &info.warnings);
    info.settings = parsePluginSettings(object.value("settings").toArray(), &info.warnings);
    info.primaryLanguageServers = parsePluginLanguageServers(object.value("primaryLanguageServers").toArray(),
                                                            info.id, &info.warnings);
    info.languageServers = parsePluginLanguageServers(object.value("languageServers").toArray(), info.id, &info.warnings);
    return info;
}

PluginRegistry& PluginRegistry::instance() {
    static PluginRegistry registry = [] {
        initBuiltInPluginResources();
        PluginRegistry created;
        created.reload();
        return created;
    }();
    return registry;
}

void PluginRegistry::reload() {
    scan({builtInPluginRoot()}, {userPluginDirectory()}, disabledIds());
}

void PluginRegistry::scan(const QStringList& builtInRoots, const QStringList& userRoots, const QStringList& disabledIds) {
    plugins_.clear();
    errors_.clear();
    qint64 remaining = kMaxManifestTotal;
    for (const QString& root : builtInRoots) {
        scanRoot(root, true, disabledIds, remaining);
    }
    for (const QString& root : userRoots) {
        scanRoot(root, false, disabledIds, remaining);
    }
}

void PluginRegistry::scanRoot(const QString& root, bool builtIn, const QStringList& disabledIds, qint64& remaining) {
    if (root.isEmpty() || pluginLink(QFileInfo(root))) {
        return;
    }
    const QDir rootDir(root);
    QStringList names;
    QDirIterator dirs(root, QDir::Dirs | QDir::NoDotAndDotDot);
    while (dirs.hasNext() && names.size() < kMaxFolders) {
        names.append(dirs.nextFileInfo().fileName());
    }
    if (dirs.hasNext()) {
        errors_.append(QStringLiteral("too many plugin folders in %1").arg(root));
    }
    std::sort(names.begin(), names.end());
    for (const QString& name : std::as_const(names)) {
        const QString directory = rootDir.filePath(name);
        const auto manifest = directory + u'/' + QLatin1StringView(kManifestName);
        if (name.startsWith(u'.') || pluginLink(QFileInfo(directory)) || !QFileInfo::exists(manifest)) {
            continue;
        }
        QString error;
        const auto bytes = readPluginFile(manifest, std::min(kMaxPluginManifestBytes, remaining), &error);
        remaining -= bytes.size();
        auto info = bytes.isEmpty() ? std::nullopt : parsePluginManifest(bytes, directory, builtIn, &error);
        if (!info) {
            errors_.append(QStringLiteral("%1: %2").arg(directory, error));
            continue;
        }
        if (!builtIn) {
            for (auto* entries : {&info->themes, &info->colorSchemes, &info->snippets, &info->translations}) {
                entries->removeIf([&directory](const PluginContribution& entry) {
                    return pluginChild(directory, QDir(directory).relativeFilePath(entry.file)).isEmpty();
                });
            }
        }
        info->enabled = !disabledIds.contains(info->id);
        for (const QString& warning : std::as_const(info->warnings)) {
            errors_.append(QStringLiteral("%1: %2").arg(info->id, warning));
        }
        // 同 id 的後者取代前者：使用者外掛可以覆寫內建外掛
        // A later plugin with the same id replaces the earlier: a user plugin can override a built-in.
        plugins_.removeIf([&info](const PluginInfo& existing) { return existing.id == info->id; });
        plugins_.append(*info);
    }
}

QList<PluginContribution> PluginRegistry::translations() const {
    QList<PluginContribution> result;
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.enabled) {
            result.append(plugin.translations);
        }
    }
    return result;
}

QList<PluginContribution> PluginRegistry::colorSchemes() const {
    QList<PluginContribution> result;
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.enabled) {
            result.append(plugin.colorSchemes);
        }
    }
    return result;
}

QList<PluginContribution> PluginRegistry::snippets() const {
    QList<PluginContribution> result;
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.enabled) {
            result.append(plugin.snippets);
        }
    }
    return result;
}

QList<PluginContribution> PluginRegistry::themes() const {
    QList<PluginContribution> result;
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.enabled) {
            result.append(plugin.themes);
        }
    }
    return result;
}

QList<PluginCommand> PluginRegistry::commands() const {
    QList<PluginCommand> result;
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.enabled) {
            result.append(plugin.commands);
        }
    }
    return result;
}

QList<PluginFormatter> PluginRegistry::formatters() const {
    QList<PluginFormatter> result;
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.enabled) {
            result.append(plugin.formatters);
        }
    }
    return result;
}

QList<PluginFileTemplate> PluginRegistry::fileTemplates() const {
    QList<PluginFileTemplate> result;
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.enabled) {
            result.append(plugin.fileTemplates);
        }
    }
    return result;
}

QList<PluginLanguageServer> PluginRegistry::primaryLanguageServers() const {
    QList<PluginLanguageServer> result;
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.enabled) {
            result.append(plugin.primaryLanguageServers);
        }
    }
    return result;
}

QList<PluginLanguageServer> PluginRegistry::languageServers() const {
    QList<PluginLanguageServer> result;
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.enabled) {
            result.append(plugin.languageServers);
        }
    }
    return result;
}

const PluginInfo* PluginRegistry::plugin(const QString& id) const {
    for (const PluginInfo& plugin : plugins_) {
        if (plugin.id == id && plugin.enabled) {
            return &plugin;
        }
    }
    return nullptr;
}

QString PluginRegistry::settingValue(const PluginInfo& plugin, const QString& key) {
    QString fallback;
    for (const PluginSetting& setting : plugin.settings) {
        if (setting.key == key) {
            fallback = setting.defaultValue;
        }
    }
    return openSettings()->value(QStringLiteral("plugins/%1/%2").arg(plugin.id, key), fallback).toString();
}

void PluginRegistry::setSettingValue(const QString& pluginId, const QString& key, const QString& value) {
    openSettings()->setValue(QStringLiteral("plugins/%1/%2").arg(pluginId, key), value);
}

QString PluginRegistry::userPluginDirectory() {
    return QFileInfo(openSettings()->fileName()).absolutePath() + u'/' + QLatin1StringView(kPluginFolder);
}

QString PluginRegistry::builtInPluginRoot() {
    return QStringLiteral(":/plugins");
}

QStringList PluginRegistry::disabledIds() {
    return openSettings()->value(QLatin1StringView(kDisabledKey)).toStringList();
}

void PluginRegistry::setDisabledIds(const QStringList& ids) {
    openSettings()->setValue(QLatin1StringView(kDisabledKey), ids);
}

}  // namespace je
