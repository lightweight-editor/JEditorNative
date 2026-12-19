#include "ui/LspManager.h"

#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/LspClient.h"
#include "core/PluginCommands.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMetaMethod>
#include <QProcess>

#include <utility>

namespace je {

namespace {

// 各語言預設的檢查伺服器（目前只有 Python 的 ruff）/ The default linter of each language; only ruff for Python so far.
QList<QStringList> defaultLinterCandidates(const QString& languageId, const QString& root) {
    QList<QStringList> candidates;
    if (languageId == QStringLiteral("python")) {
        candidates.append({QStringLiteral("ruff"), QStringLiteral("server")});
    }
    // 外掛掛在這個語言上的第二個伺服器（ESLint、Tailwind…），條件成立的才算；每個語言只用第一個找得到的
    // Second servers plugins attach to this language (ESLint, Tailwind…), when their conditions hold;
    // each language uses only the first one that can be found.
    CommandContext context;
    context.projectRoot = root;
    context.language = languageId;
    const PathExists exists = [](const QString& path) { return QFileInfo::exists(path); };
    for (const PluginLanguageServer& server : PluginRegistry::instance().languageServers()) {
        if (server.language == languageId && commandApplies(server.when, context, exists)) {
            if (const PluginInfo* plugin = PluginRegistry::instance().plugin(server.pluginId); plugin != nullptr && !plugin->builtIn) {
                context.pluginDir = plugin->directory;
            }
            candidates.append(substituteCommandArguments(server.command, context));
        }
    }
    return candidates;
}

}  // namespace

QString LspManager::bundledPythonServer() {
    const QFileInfo server(QCoreApplication::applicationDirPath() + QStringLiteral("/servers/") + executableName(QStringLiteral("ty")));
    return server.isFile() && server.isExecutable() ? server.absoluteFilePath() : QString();
}

LspManager::LspManager(QObject* parent) : QObject(parent) {}

LspManager::~LspManager() {
    // 子物件會在 QObject 解構時刪掉；這裡只是讓順序明確 / Children go with QObject; this only makes the order explicit.
    for (LspClient* client : std::as_const(clients_)) {
        delete client;
    }
    for (LspClient* client : std::as_const(linters_)) {
        delete client;
    }
    clients_.clear();
    linters_.clear();
}

void LspManager::setProjectRoot(const QString& root) {
    setProject(ProjectLayout(root));
}

void LspManager::setProject(const ProjectLayout& project) {
    if (project == project_) {
        return;
    }
    const auto previous = std::exchange(project_, project);
    if (previous.root() != project.root()) {
        restartAll();
        return;
    }
    const auto folders = project.workspaceFolders();
    if (folders != previous.workspaceFolders()) {
        // 僅重新啟動未訂閱目錄通知的伺服器，現有的編輯器會再送出未存文件。
        // Only restart peers that did not subscribe. Open editors replay their current unsaved buffers.
        for (auto* group : {&clients_, &linters_}) {
            const auto languages = group->keys();
            for (const auto& language : languages) {
                auto* client = group->value(language);
                if (!client || client->setWorkspaceFolders(folders)) {
                    continue;
                }
                group->remove(language);
                client->disconnect(this);
                client->stop();
                client->deleteLater();
                if (group == &linters_) {
                    linterFor(language);
                } else {
                    clientFor(language);
                }
            }
        }
    }
    const auto paths = diagnosedPaths();
    for (const auto& path : paths) {
        if (previous.contains(path) && !project.contains(path)) {
            const auto key = pathKey(path);
            diagnostics_.remove(key);
            linterDiagnostics_.remove(key);
            diagnosticPaths_.remove(key);
            emit diagnosticsChanged(path);
        }
    }
}

void LspManager::restartAll() {
    stopAll();
    unavailable_.clear();
    lintersUnavailable_.clear();
    const QStringList paths = diagnosticPaths_.values();
    diagnostics_.clear();
    linterDiagnostics_.clear();
    diagnosticPaths_.clear();
    for (const QString& path : paths) {
        emit diagnosticsChanged(path);
    }
    emit statusChanged(statusText());
}

void LspManager::stopAll() {
    for (QHash<QString, LspClient*>* group : {&clients_, &linters_}) {
        for (LspClient* client : std::as_const(*group)) {
            client->disconnect(this);
            client->stop();
            client->deleteLater();
        }
        group->clear();
    }
}

void LspManager::setRemotePythonServer(const QStringList& command) {
    if (remotePythonServer_ != command) {
        remotePythonServer_ = command;
        restartAll();
    }
}

QStringList LspManager::resolveCommand(const QString& languageId) const {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QStringList override = serverOverride(*settings, languageId);
    const QStringList searchDirs = virtualEnvBinDirs(project_.root());
    const ProgramFinder finder = [&searchDirs](const QString& program) { return findProgram(program, searchDirs); };
    if (!override.isEmpty()) {
        return resolveServerCommand({override}, finder);
    }
    if (languageId == QStringLiteral("python") && !remotePythonServer_.isEmpty()) {
        return remotePythonServer_;
    }
    if (languageId == QStringLiteral("python")) {
        const QString server = bundledPythonServer();
        if (!server.isEmpty()) {
            return {server, QStringLiteral("server")};
        }
    }
    return resolveServerCommand(primaryServerCandidates(languageId, project_.root()), finder);
}

QStringList LspManager::resolveLinterCommand(const QString& languageId) const {
    const QString setting =
        openSettings()->value(QLatin1StringView(settings_keys::kLinterPrefix) + languageId).toString().trimmed();
    if (setting == QLatin1StringView(settings_keys::kLinterDisabled)
        || (languageId == QStringLiteral("python") && setting.isEmpty() && !bundledPythonServer().isEmpty())) {
        return {};
    }
    const QStringList searchDirs = virtualEnvBinDirs(project_.root());
    const ProgramFinder finder = [&searchDirs](const QString& program) { return findProgram(program, searchDirs); };
    const QList<QStringList> candidates =
        setting.isEmpty() ? defaultLinterCandidates(languageId, project_.root()) : QList<QStringList>{QProcess::splitCommand(setting)};
    return resolveServerCommand(candidates, finder);
}

void LspManager::storeDiagnostics(const QString& path, const QJsonArray& array, bool linter) {
    const QString key = pathKey(path);
    QHash<QString, QList<Diagnostic>>& store = linter ? linterDiagnostics_ : diagnostics_;
    const QList<Diagnostic> parsed = parseDiagnostics(array);
    if (parsed.isEmpty()) {
        store.remove(key);
    } else {
        store.insert(key, parsed);
    }
    if (diagnostics_.contains(key) || linterDiagnostics_.contains(key)) {
        diagnosticPaths_.insert(key, path);
    } else {
        diagnosticPaths_.remove(key);
    }
    emit diagnosticsChanged(path);
}

LspClient* LspManager::startClient(const QString& languageId, const QStringList& command, bool linter) {
    auto* client = new LspClient(this);
    connect(client, &LspClient::logMessage, this, &LspManager::log);
    connect(client, &LspClient::workspaceEditRequested, this, [this](const WorkspaceEdits& edits, WorkspaceEditReply reply) {
        if (isSignalConnected(QMetaMethod::fromSignal(&LspManager::workspaceEditRequested))) {
            emit workspaceEditRequested(edits, std::move(reply));
        } else {
            reply(false);
        }
    });
    connect(client, &LspClient::ready, this, [this] { emit statusChanged(statusText()); });
    connect(client, &LspClient::diagnosticsPublished, this,
            [this, linter](const QString& path, const QJsonArray& array) { storeDiagnostics(path, array, linter); });
    connect(client, &LspClient::stopped, this, [this, languageId, client, linter](bool crashed) {
        QHash<QString, LspClient*>& group = linter ? linters_ : clients_;
        if (group.value(languageId) != client) {
            return;
        }
        group.remove(languageId);
        client->deleteLater();
        if (crashed) {
            // 當掉的伺服器不自動重啟，免得一直循環；用「重新啟動語言伺服器」重試
            // A crashed server is not restarted automatically, to avoid a loop; Restart Language Servers retries.
            if (linter) {
                lintersUnavailable_.insert(languageId);
            } else {
                unavailable_.insert(languageId, tr("server stopped"));
            }
            emit log(tr("%1 language server stopped unexpectedly").arg(languageId));
        }
        emit statusChanged(statusText());
    });
    if (!client->start(command, project_.root(), project_.workspaceFolders())) {
        delete client;
        return nullptr;
    }
    emit log(tr("Started %1 for %2").arg(command.join(u' '), languageId));
    return client;
}

LspClient* LspManager::clientFor(const QString& languageId) {
    if (languageId.isEmpty() || project_.root().isEmpty()) {
        return nullptr;
    }
    if (LspClient* existing = clients_.value(languageId)) {
        return existing;
    }
    if (unavailable_.contains(languageId)) {
        return nullptr;
    }
    const QStringList command = resolveCommand(languageId);
    if (command.isEmpty() && primaryServerCandidates(languageId, project_.root()).isEmpty()
        && serverOverride(*openSettings(), languageId).isEmpty()) {
        return nullptr;
    }
    LspClient* client = command.isEmpty() ? nullptr : startClient(languageId, command, false);
    if (client == nullptr) {
        unavailable_.insert(languageId, command.isEmpty() ? tr("no language server found")
                                                          : tr("could not start %1").arg(QFileInfo(command.first()).fileName()));
        emit statusChanged(statusText());
        return nullptr;
    }
    clients_.insert(languageId, client);
    emit statusChanged(statusText());
    emit clientStarted(languageId, client);
    return client;
}

LspClient* LspManager::linterFor(const QString& languageId) {
    if (languageId.isEmpty() || project_.root().isEmpty()) {
        return nullptr;
    }
    if (LspClient* existing = linters_.value(languageId)) {
        return existing;
    }
    if (lintersUnavailable_.contains(languageId)) {
        return nullptr;
    }
    const QStringList command = resolveLinterCommand(languageId);
    LspClient* client = command.isEmpty() ? nullptr : startClient(languageId, command, true);
    if (client == nullptr) {
        // 沒裝 ruff 很正常，不必當成錯誤顯示 / Not having ruff is normal and not shown as an error.
        lintersUnavailable_.insert(languageId);
        return nullptr;
    }
    linters_.insert(languageId, client);
    emit statusChanged(statusText());
    emit linterStarted(languageId, client);
    return client;
}

QList<Diagnostic> LspManager::diagnostics(const QString& path) const {
    const QString key = pathKey(path);
    return diagnostics_.value(key) + linterDiagnostics_.value(key);
}

QStringList LspManager::diagnosedPaths() const {
    return diagnosticPaths_.values();
}

QString LspManager::statusText() const {
    QStringList parts;
    for (auto it = clients_.cbegin(); it != clients_.cend(); ++it) {
        QString text = QStringLiteral("%1: %2%3").arg(it.key(), it.value()->serverName(),
                                                      it.value()->isReady() ? QString() : tr(" (starting)"));
        if (const LspClient* linter = linters_.value(it.key())) {
            text += QStringLiteral(" + ") + linter->serverName();
        }
        parts.append(text);
    }
    for (auto it = unavailable_.cbegin(); it != unavailable_.cend(); ++it) {
        parts.append(QStringLiteral("%1: %2").arg(it.key(), it.value()));
    }
    return parts.join(QStringLiteral("  |  "));
}

}  // namespace je
