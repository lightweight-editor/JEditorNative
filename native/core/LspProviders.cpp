#include "core/LspProviders.h"

#include "core/Interpreter.h"
#include "core/ExtraLanguageServers.h"
#include "core/LanguageServers.h"
#include "core/LspTypes.h"
#include "core/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <utility>
#include <QSet>

namespace je {

namespace {

// 單一說明檔就能宣告數千個指令，不能按它們的數量無限建立行程。
// A single manifest can declare thousands of commands. Limit simultaneous processes per language.
constexpr qsizetype kMaxProviders = 16;

QList<LspProvider> primaryChoices(const LspCatalog& catalog, const std::atomic_bool& cancelled) {
    QList<LspProvider> choices;
    CommandContext context;
    context.projectRoot = catalog.root;
    context.language = catalog.language;
    const PathExists exists = [&cancelled](const QString& path) { return !cancelled && QFileInfo::exists(path); };
    for (const auto& plugin : catalog.plugins) {
        if (!plugin.enabled) {
            continue;
        }
        context.pluginDir = plugin.builtIn ? QString() : plugin.directory;
        for (const auto& entry : plugin.primaryLanguageServers) {
            if (cancelled) {
                return {};
            }
            if (entry.language == catalog.language && commandApplies(entry.when, context, exists)) {
                choices.append({ProviderRole::Primary, substituteCommandArguments(entry.command, context), plugin.id});
            }
        }
    }
    if (catalog.language == "json" || catalog.language == "jsonc" || catalog.language == "markdown") {
        const QString helper = QDir(catalog.applicationDir).filePath(executableName("JEditorDocs"));
        if (QFileInfo(helper).isExecutable()) {
            choices.append({ProviderRole::Primary, {helper, catalog.language}, {}});
        }
    }
    for (const auto& command : catalog.defaults) {
        choices.append({ProviderRole::Primary, command, {}});
    }
    return choices;
}

QList<ExtraServerSpec> additionalChoices(const LspCatalog& catalog, const QString& setting, bool bundled,
                                         const std::atomic_bool& cancelled) {
    ExtraServerSources sources;
    sources.setting = setting;
    sources.skipBuiltIn = bundled;
    QHash<QString, QString> directories;
    for (const auto& plugin : catalog.plugins) {
        if (plugin.enabled) {
            sources.plugins.append(plugin.languageServers);
            if (!plugin.builtIn) {
                directories.insert(plugin.id, plugin.directory);
            }
        }
    }
    sources.pluginDirectory = [&directories](const QString& id) { return directories.value(id); };
    const PathExists exists = [&cancelled](const QString& path) { return !cancelled && QFileInfo::exists(path); };
    return resolveExtraServers(catalog.language, catalog.root, sources, exists);
}

class Resolver {
public:
    explicit Resolver(const QString& root) : dirs_(virtualEnvBinDirs(root)) {}

    bool add(const LspProvider& candidate, bool remote = false) {
        if (candidate.command.isEmpty()) {
            return false;
        }
        auto resolved = candidate;
        const auto program = candidate.command.first();
        if (!remote && !programs_.contains(program)) {
            programs_.insert(program, QDir::fromNativeSeparators(findProgram(program, dirs_)));
        }
        resolved.command[0] = remote ? program : programs_.value(program);
        if (resolved.command.first().isEmpty()) {
            return false;
        }
        QStringList key = resolved.command;
        key[0] = pathKey(resolved.command.first());
        if (commands_.contains(key)) {
            return false;
        }
        if (plan.providers.size() == kMaxProviders) {
            plan.truncated = true;
            return false;
        }
        commands_.insert(key);
        plan.providers.append(resolved);
        return true;
    }

    LspPlan plan;

private:
    const QStringList dirs_;
    QHash<QString, QString> programs_;
    QSet<QStringList> commands_;
};

}  // namespace

LspCatalog lspCatalog(const QString& language, const QString& root) {
    return {language, root, QCoreApplication::applicationDirPath(), defaultServerCandidates(language),
            PluginRegistry::instance().plugins()};
}

QString bundledPythonServer(const QString& applicationDir) {
    const QFileInfo server(QDir(applicationDir).filePath("servers/" + executableName("ty")));
    return server.isFile() && server.isExecutable() ? server.absoluteFilePath() : QString();
}

QList<QStringList> primaryServerCandidates(const LspCatalog& catalog) {
    QList<QStringList> result;
    const std::atomic_bool cancelled{false};
    for (const auto& candidate : primaryChoices(catalog, cancelled)) {
        result.append(candidate.command);
    }
    return result;
}

LspPlan resolveProviders(const LspCatalog& catalog, const std::atomic_bool& cancelled,
                         const QStringList& remotePythonServer) {
    if (cancelled || catalog.root.isEmpty() || catalog.language.isEmpty()) {
        return {};
    }
    const auto settings = openSettings();
    const auto primary = serverOverride(*settings, catalog.language);
    const auto linter = settings->value(QLatin1StringView(settings_keys::kLinterPrefix) + catalog.language).toString().trimmed();
    const QString ty = catalog.language == "python" ? bundledPythonServer(catalog.applicationDir) : QString();
    QList<LspProvider> candidates;
    const bool remote = primary.isEmpty() && catalog.language == "python" && !remotePythonServer.isEmpty();
    if (remote) {
        candidates.append({ProviderRole::Primary, remotePythonServer, {}});
    } else if (!primary.isEmpty()) {
        candidates.append({ProviderRole::Primary, primary, {}});
    } else if (!ty.isEmpty()) {
        candidates.append({ProviderRole::Primary, {ty, "server"}, {}});
    } else {
        candidates = primaryChoices(catalog, cancelled);
    }
    Resolver resolver(catalog.root);
    resolver.plan.primaryConfigured = !candidates.isEmpty();
    for (const auto& candidate : candidates) {
        if (cancelled || resolver.add(candidate, remote)) {
            break;
        }
    }
    for (const auto& candidate : additionalChoices(catalog, linter, !ty.isEmpty(), cancelled)) {
        if (cancelled || resolver.plan.truncated) {
            break;
        }
        resolver.add({ProviderRole::Additional, candidate.command, candidate.id, candidate.formatting});
    }
    return cancelled ? LspPlan{} : resolver.plan;
}

}  // namespace je
