#include "core/ExtraLanguageServers.h"

#include "core/Settings.h"

#include <QProcess>
#include <QSet>

#include <algorithm>

namespace je {

namespace {

constexpr char kHoverSeparator[] = "\n\n";

// 設定裡的指令：一行一個，以引號規則切開，不經殼層 / Commands from the setting: one per line, split by quoting rules
// without a shell.
QList<ExtraServerSpec> settingServers(const QString& setting) {
    QList<ExtraServerSpec> specs;
    const QStringList lines = setting.split(u'\n', Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const QStringList command = QProcess::splitCommand(line.trimmed());
        if (!command.isEmpty()) {
            specs.append({QStringLiteral("setting:%1").arg(specs.size()), command, false});
        }
    }
    return specs;
}

QList<ExtraServerSpec> pluginServers(const QString& languageId, const QString& projectRoot, const ExtraServerSources& sources,
                                     const PathExists& exists) {
    QList<ExtraServerSpec> specs;
    QHash<QString, int> perPlugin;
    for (const PluginLanguageServer& server : sources.plugins) {
        if (server.language != languageId) {
            continue;
        }
        // 序號依外掛在這個語言裡各自計算，別的外掛增減不會改變這個伺服器的識別
        // Numbered per plugin within the language, so another plugin coming or going never changes this server's identity.
        const int index = perPlugin.value(server.pluginId);
        perPlugin.insert(server.pluginId, index + 1);
        CommandContext context;
        context.projectRoot = projectRoot;
        context.language = languageId;
        if (!commandApplies(server.when, context, exists)) {
            continue;
        }
        context.pluginDir = sources.pluginDirectory ? sources.pluginDirectory(server.pluginId) : QString();
        const QStringList command = substituteCommandArguments(server.command, context);
        if (!command.isEmpty()) {
            specs.append({QStringLiteral("plugin:%1:%2").arg(server.pluginId, QString::number(index)), command, server.formatting});
        }
    }
    return specs;
}

}  // namespace

QList<QStringList> builtInExtraServers(const QString& languageId) {
    if (languageId == QStringLiteral("python")) {
        return {{QStringLiteral("ruff"), QStringLiteral("server")}};
    }
    return {};
}

QList<ExtraServerSpec> resolveExtraServers(const QString& languageId, const QString& projectRoot,
                                           const ExtraServerSources& sources, const PathExists& exists) {
    const QString setting = sources.setting.trimmed();
    if (setting == QLatin1StringView(settings_keys::kLinterDisabled)) {
        return {};
    }
    QList<ExtraServerSpec> candidates;
    if (!setting.isEmpty()) {
        candidates = settingServers(setting);
    } else if (!sources.skipBuiltIn) {
        for (const QStringList& command : builtInExtraServers(languageId)) {
            candidates.append({QStringLiteral("builtin:") + command.first(), command, false});
        }
    }
    candidates += pluginServers(languageId, projectRoot, sources, exists);
    QList<ExtraServerSpec> specs;
    QSet<QStringList> seen;
    for (const ExtraServerSpec& spec : std::as_const(candidates)) {
        if (!seen.contains(spec.command)) {
            seen.insert(spec.command);
            specs.append(spec);
        }
    }
    return specs;
}

qsizetype formattingServerIndex(const QList<ExtraServerSpec>& specs) {
    const auto found = std::find_if(specs.cbegin(), specs.cend(), [](const ExtraServerSpec& spec) { return spec.formatting; });
    return found == specs.cend() ? -1 : found - specs.cbegin();
}

void replaceServerDiagnostics(QHash<QString, QList<Diagnostic>>& byServer, const QString& serverKey, QList<Diagnostic> diagnostics) {
    if (diagnostics.isEmpty()) {
        byServer.remove(serverKey);
    } else {
        byServer.insert(serverKey, std::move(diagnostics));
    }
}

QList<Diagnostic> mergeServerDiagnostics(const QHash<QString, QList<Diagnostic>>& byServer) {
    QStringList keys = byServer.keys();
    keys.sort();
    QList<Diagnostic> merged;
    for (const QString& key : std::as_const(keys)) {
        merged += byServer.value(key);
    }
    return merged;
}

QList<CompletionEntry> mergeCompletions(const QList<QList<CompletionEntry>>& perServer) {
    QList<CompletionEntry> merged;
    // 同名的類別可以從不同模組匯入，所以來源也算在內 / One name can be imported from several modules, so its origin counts.
    QSet<std::pair<QString, int>> seen;
    for (const QList<CompletionEntry>& entries : perServer) {
        for (const CompletionEntry& entry : entries) {
            const std::pair<QString, int> key{entry.label + u'\n' + entry.origin, entry.kind};
            if (!seen.contains(key)) {
                seen.insert(key);
                merged.append(entry);
            }
        }
    }
    return merged;
}

QList<CodeActionEntry> concatCodeActions(QList<CodeActionEntry> primary,
                                         const QList<std::pair<QString, QList<CodeActionEntry>>>& extras) {
    for (const auto& [serverId, actions] : extras) {
        for (CodeActionEntry entry : actions) {
            entry.fromLinter = true;
            entry.serverId = serverId;
            primary.append(std::move(entry));
        }
    }
    return primary;
}

QString mergeHoverText(const QString& primary, const QStringList& extras) {
    if (!primary.trimmed().isEmpty()) {
        return primary;
    }
    QStringList texts;
    for (const QString& text : extras) {
        if (!text.trimmed().isEmpty()) {
            texts.append(text);
        }
    }
    return texts.join(QLatin1StringView(kHoverSeparator));
}

}  // namespace je
