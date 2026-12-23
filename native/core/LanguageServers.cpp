#include "core/LanguageServers.h"

#include "core/Interpreter.h"
#include "core/LanguageRegistry.h"
#include "core/PluginCommands.h"
#include "core/PluginRegistry.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QStandardPaths>

namespace je {

QString languageIdForPath(const QString& path) {
    return LanguageRegistry::instance().idForPath(path);
}

QList<QStringList> defaultServerCandidates(const QString& languageId) {
    // 伺服器清單來自語言外掛的 servers，依偏好排序（Python 先試型別推論最完整的）
    // The candidates come from the language plugin's servers, most preferred first (for Python, the
    // most complete type inference first).
    const LanguageDefinition* language = LanguageRegistry::instance().byId(languageId);
    return language != nullptr ? language->servers : QList<QStringList>();
}

QList<QStringList> primaryServerCandidates(const QString& languageId, const QString& root) {
    QList<QStringList> candidates;
    const auto& registry = PluginRegistry::instance();
    const PathExists exists = [](const QString& path) { return QFileInfo::exists(path); };
    for (const PluginLanguageServer& server : registry.primaryLanguageServers()) {
        if (server.language != languageId) {
            continue;
        }
        CommandContext context;
        context.projectRoot = root;
        context.language = languageId;
        if (!commandApplies(server.when, context, exists)) {
            continue;
        }
        if (const auto* plugin = registry.plugin(server.pluginId); plugin && !plugin->builtIn) {
            context.pluginDir = plugin->directory;
        }
        candidates.append(substituteCommandArguments(server.command, context));
    }
    // 外掛可替換輕量的內建伺服器 / Installed plugins can replace the bundled document server.
    if (languageId == "json" || languageId == "jsonc" || languageId == "markdown") {
        const QString helper = QCoreApplication::applicationDirPath() + u'/' + executableName(QStringLiteral("JEditorDocs"));
        if (QFileInfo(helper).isExecutable()) {
            candidates.append({helper, languageId});
        }
    }
    candidates.append(defaultServerCandidates(languageId));
    return candidates;
}

QStringList resolveServerCommand(const QList<QStringList>& candidates, const ProgramFinder& finder) {
    for (const QStringList& candidate : candidates) {
        if (candidate.isEmpty()) {
            continue;
        }
        const QString program = finder(candidate.first());
        if (program.isEmpty()) {
            continue;
        }
        QStringList command = candidate;
        command[0] = program;
        return command;
    }
    return {};
}

QString findProgram(const QString& program, const QStringList& extraDirs) {
    if (QFileInfo(program).isAbsolute()) {
        return QFileInfo(program).isExecutable() ? program : QString();
    }
    if (!extraDirs.isEmpty()) {
        const QString found = QStandardPaths::findExecutable(program, extraDirs);
        if (!found.isEmpty()) {
            return found;
        }
    }
    return QStandardPaths::findExecutable(program);
}

QJsonObject pythonServerConfiguration(const QString& interpreter, bool wholeProject) {
    QJsonObject ty;
    QJsonObject python;
    QJsonObject sections;
    if (!interpreter.isEmpty()) {
        // ty 的 sysPrefix 也接受直譯器的路徑，由它自己找出環境 / ty's sysPrefix also takes an interpreter and finds the environment itself.
        const QJsonObject executable{{"sysPrefix", interpreter}};
        const QJsonObject environment{{"executable", executable}};
        ty.insert("pythonExtension", QJsonObject{{"activeEnvironment", environment}});
        python.insert("pythonPath", interpreter);
    }
    if (wholeProject) {
        // pyright 與 basedpyright 會用整段或帶點的名稱問 / pyright and basedpyright ask by whole or dotted section name.
        const QJsonObject analysis{{"diagnosticMode", "workspace"}};
        ty.insert("diagnosticMode", "workspace");
        python.insert("analysis", analysis);
        sections = {{"python.analysis", analysis}, {"basedpyright.analysis", analysis}, {"basedpyright", QJsonObject{{"analysis", analysis}}}};
    }
    if (!ty.isEmpty()) {
        sections.insert("ty", ty);
        sections.insert("python", python);
    }
    return sections;
}

}  // namespace je
