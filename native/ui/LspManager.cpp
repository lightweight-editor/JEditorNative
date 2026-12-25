#include "ui/LspManager.h"

#include "core/FileIndex.h"
#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/LspClient.h"
#include "core/LspFeatures.h"
#include "core/WorkspaceDiagnostics.h"
#include "core/PluginCommands.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "ui/NotificationCenter.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMetaMethod>
#include <QPointer>
#include <QProcess>

#include <algorithm>
#include <utility>

namespace je {

namespace {

// 附加伺服器的診斷鍵：不會是空字串，所以排在主要伺服器（空字串）之後
// The diagnostics key of an additional server: never empty, so it sorts after the primary server's empty key.
QString extraKey(const QString& languageId, const QString& extraId) {
    return extraId.isEmpty() ? QString() : languageId + u'\n' + extraId;
}

constexpr char kWholeProjectKey[] = "problems/wholeProject";
// 整個專案的結果另外存放：檔案開著時以伺服器推送的為準，關掉後才用這一份
// Whole-project results are kept apart: while a file is open the pushed ones count, and these take over once it closes.
constexpr char kProjectSuffix[] = "\n*";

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
    for (const QList<ExtraServer>& servers : std::as_const(extras_)) {
        for (const ExtraServer& server : servers) {
            delete server.client;
        }
    }
    clients_.clear();
    extras_.clear();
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
        const auto languages = clients_.keys();
        for (const auto& language : languages) {
            auto* client = clients_.value(language);
            if (client && !client->setWorkspaceFolders(folders)) {
                restartPrimary(language);
            }
        }
        restartExtraServers(folders);
    }
    const auto paths = diagnosedPaths();
    for (const auto& path : paths) {
        if (previous.contains(path) && !project.contains(path)) {
            const auto key = pathKey(path);
            diagnostics_.remove(key);
            diagnosticPaths_.remove(key);
            emit diagnosticsChanged(path);
        }
    }
}

void LspManager::restartPrimary(const QString& languageId) {
    if (LspClient* client = clients_.take(languageId)) {
        clearProjectDiagnostics(QString());
        client->disconnect(this);
        client->stop();
        client->deleteLater();
        clientFor(languageId);
    }
}

QString LspManager::pythonInterpreter() const {
    // 遠端伺服器在另一台電腦上，本機的直譯器對它沒有意義 / A remote server runs elsewhere, where a local interpreter means nothing.
    if (!interpreterSource_ || !remotePythonServer_.isEmpty()) {
        return {};
    }
    const QString python = interpreterSource_();
    return isPythonEnvironment(python) ? python : QString();
}

void LspManager::refreshPythonInterpreter() {
    const QString python = QStringLiteral("python");
    if (clients_.contains(python) && pythonInterpreter() != startedInterpreter_) {
        restartPrimary(python);
    }
}

void LspManager::restartAll() {
    stopAll();
    unavailable_.clear();
    extrasUnavailable_.clear();
    extrasResolved_.clear();
    const QStringList paths = diagnosticPaths_.values();
    diagnostics_.clear();
    diagnosticPaths_.clear();
    for (const QString& path : paths) {
        emit diagnosticsChanged(path);
    }
    emit statusChanged(statusText());
}

void LspManager::stopAll() {
    QList<LspClient*> running = clients_.values();
    for (const QList<ExtraServer>& servers : std::as_const(extras_)) {
        for (const ExtraServer& server : servers) {
            running.append(server.client);
        }
    }
    for (LspClient* client : std::as_const(running)) {
        client->disconnect(this);
        client->stop();
        client->deleteLater();
    }
    clients_.clear();
    extras_.clear();
}

void LspManager::setRemotePythonServer(const QStringList& command, const QProcessEnvironment& environment) {
    if (remotePythonServer_ != command || remoteEnvironment_ != environment) {
        remotePythonServer_ = command;
        remoteEnvironment_ = environment;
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

QList<ExtraServerSpec> LspManager::resolveExtraSpecs(const QString& languageId) const {
    ExtraServerSources sources;
    sources.setting = openSettings()->value(QLatin1StringView(settings_keys::kLinterPrefix) + languageId).toString();
    // 附了 ty 的 Python 預設不再加 ruff；外掛的附加伺服器照樣啟動
    // With ty bundled, Python no longer adds ruff by default; plugin servers still start.
    sources.skipBuiltIn = languageId == QStringLiteral("python") && !bundledPythonServer().isEmpty();
    sources.plugins = PluginRegistry::instance().languageServers();
    sources.pluginDirectory = [](const QString& pluginId) {
        const PluginInfo* plugin = PluginRegistry::instance().plugin(pluginId);
        return plugin != nullptr && !plugin->builtIn ? plugin->directory : QString();
    };
    const PathExists exists = [](const QString& path) { return QFileInfo::exists(path); };
    return resolveExtraServers(languageId, project_.root(), sources, exists);
}

void LspManager::storeDiagnostics(const QString& path, const QJsonArray& array, const QString& serverKey) {
    const QString key = pathKey(path);
    QHash<QString, QList<Diagnostic>>& byServer = diagnostics_[key];
    replaceServerDiagnostics(byServer, serverKey, parseDiagnostics(array));
    if (byServer.isEmpty()) {
        diagnostics_.remove(key);
        diagnosticPaths_.remove(key);
    } else {
        diagnosticPaths_.insert(key, path);
    }
    emit diagnosticsChanged(path);
}

LspClient* LspManager::startClient(const QString& languageId, const QStringList& command, const QString& extraId) {
    auto* client = new LspClient(this);
    connect(client, &LspClient::logMessage, this, &LspManager::log);
    connect(client, &LspClient::workspaceEditRequested, this, [this](const WorkspaceEdits& edits, WorkspaceEditReply reply) {
        if (isSignalConnected(QMetaMethod::fromSignal(&LspManager::workspaceEditRequested))) {
            emit workspaceEditRequested(edits, std::move(reply));
        } else {
            reply(false);
        }
    });
    connect(client, &LspClient::ready, this, [this, client, serverKey = extraKey(languageId, extraId)] {
        watchWholeProject(client, serverKey);
        emit statusChanged(statusText());
    });
    connect(client, &LspClient::documentClosed, this, &LspManager::diagnosticsChanged);
    // 每個伺服器的診斷只被它自己的 publishDiagnostics 換掉 / Each server's diagnostics are replaced only by its own publishDiagnostics.
    connect(client, &LspClient::diagnosticsPublished, this,
            [this, client, serverKey = extraKey(languageId, extraId)](const QString& path, const QJsonArray& array) {
                // 替查詢暫時開啟的檔案，不讓問題視窗跟著閃 / Files opened for a query must not make the Problems window flicker.
                if (!client->isLent(path)) {
                    storeDiagnostics(path, array, serverKey);
                }
            });
    connect(client, &LspClient::stopped, this, [this, languageId, client, extraId](bool crashed) {
        onClientStopped(languageId, client, extraId, crashed);
    });
    if (languageId == QStringLiteral("python") && extraId.isEmpty()) {
        startedInterpreter_ = pythonInterpreter();
        client->setConfiguration(pythonServerConfiguration(startedInterpreter_, checksWholeProject()));
    }
    const bool remote = !remotePythonServer_.isEmpty() && command == remotePythonServer_;
    if (!client->start(command, project_.root(), project_.workspaceFolders(),
                       remote ? remoteEnvironment_ : QProcessEnvironment(QProcessEnvironment::InheritFromParent))) {
        delete client;
        return nullptr;
    }
    emit log(tr("Started %1 for %2").arg(command.join(u' '), languageId));
    return client;
}

void LspManager::onClientStopped(const QString& languageId, LspClient* client, const QString& extraId, bool crashed) {
    if (extraId.isEmpty()) {
        if (clients_.value(languageId) != client) {
            return;
        }
        clients_.remove(languageId);
    } else {
        QList<ExtraServer>& servers = extras_[languageId];
        const auto removed = servers.removeIf([client](const ExtraServer& server) { return server.client == client; });
        if (removed == 0) {
            return;
        }
        // 正常結束的附加伺服器下次用到時再啟動 / An additional server that ended normally starts again on next use.
        extrasResolved_.remove(languageId);
    }
    client->deleteLater();
    clearProjectDiagnostics(extraKey(languageId, extraId));
    if (crashed) {
        // 當掉的伺服器不自動重啟，免得一直循環；用「重新啟動語言伺服器」重試
        // A crashed server is not restarted automatically, to avoid a loop; Restart Language Servers retries.
        if (extraId.isEmpty()) {
            unavailable_.insert(languageId, tr("server stopped"));
        } else {
            extrasUnavailable_[languageId].insert(extraId);
        }
        emit log(tr("%1 language server stopped unexpectedly").arg(languageId));
        // 通知附上只重啟這一個伺服器的動作；編輯器收到 clientStarted / linterStarted 後自己接回去
        // The notification offers restarting just this server; editors reattach on clientStarted / linterStarted.
        const auto restart = [guard = QPointer(this), languageId, extraId] {
            if (guard == nullptr) {
                return;
            }
            if (extraId.isEmpty()) {
                guard->unavailable_.remove(languageId);
                guard->clientFor(languageId);
            } else {
                guard->extrasUnavailable_[languageId].remove(extraId);
                guard->extrasResolved_.remove(languageId);
                guard->ensureExtraServers(languageId);
            }
            emit guard->statusChanged(guard->statusText());
        };
        NotificationCenter::post(this, {.group = QStringLiteral("Language Servers"), .type = NotificationType::Error,
                                        .title = tr("%1 language server stopped unexpectedly").arg(languageId),
                                        .actions = {{tr("Restart"), restart}}});
    }
    emit statusChanged(statusText());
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
    LspClient* client = command.isEmpty() ? nullptr : startClient(languageId, command, QString());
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

QList<LspManager::ExtraServer> LspManager::ensureExtraServers(const QString& languageId) {
    if (languageId.isEmpty() || project_.root().isEmpty()) {
        return {};
    }
    if (!extrasResolved_.contains(languageId)) {
        // 先標記：啟動時發出的 linterStarted 可能讓編輯器再問一次 / Marked first: linterStarted, emitted while
        // starting, may make an editor ask again.
        extrasResolved_.insert(languageId);
        startExtraServers(languageId);
    }
    return extras_.value(languageId);
}

QList<LspManager::ExtraServer> LspManager::extraServers(const QString& languageId) const {
    return extras_.value(languageId);
}

LspClient* LspManager::linterFor(const QString& languageId) {
    const QList<ExtraServer> servers = ensureExtraServers(languageId);
    return servers.isEmpty() ? nullptr : servers.constFirst().client;
}

void LspManager::startExtraServers(const QString& languageId) {
    const QStringList searchDirs = virtualEnvBinDirs(project_.root());
    const ProgramFinder finder = [&searchDirs](const QString& program) { return findProgram(program, searchDirs); };
    for (const ExtraServerSpec& spec : resolveExtraSpecs(languageId)) {
        const QList<ExtraServer>& running = extras_.value(languageId);
        const bool started = std::any_of(running.cbegin(), running.cend(), [&spec](const ExtraServer& server) { return server.id == spec.id; });
        if (started || extrasUnavailable_.value(languageId).contains(spec.id)) {
            continue;
        }
        const QStringList command = resolveServerCommand({spec.command}, finder);
        LspClient* client = command.isEmpty() ? nullptr : startClient(languageId, command, spec.id);
        if (client == nullptr) {
            // 沒裝 ruff、ESLint 很正常，不必當成錯誤顯示 / Not having ruff or ESLint is normal and not shown as an error.
            extrasUnavailable_[languageId].insert(spec.id);
            continue;
        }
        extras_[languageId].append({spec.id, client, spec.formatting});
        emit statusChanged(statusText());
        emit linterStarted(languageId, client);
    }
}

// 不接受新工作區資料夾的附加伺服器要重新啟動；現有的編輯器會再送出未存文件
// Additional servers that cannot take the new workspace folders are restarted; open editors replay their buffers.
void LspManager::restartExtraServers(const QStringList& folders) {
    const QStringList languages = extras_.keys();
    for (const QString& language : languages) {
        QList<LspClient*> stale;
        for (const ExtraServer& server : extras_.value(language)) {
            if (server.client != nullptr && !server.client->setWorkspaceFolders(folders)) {
                stale.append(server.client);
            }
        }
        if (stale.isEmpty()) {
            continue;
        }
        extras_[language].removeIf([&stale](const ExtraServer& server) { return stale.contains(server.client); });
        for (LspClient* client : std::as_const(stale)) {
            client->disconnect(this);
            client->stop();
            client->deleteLater();
        }
        extrasResolved_.remove(language);
        ensureExtraServers(language);
    }
}

QList<Diagnostic> LspManager::diagnostics(const QString& path) const {
    QHash<QString, QList<Diagnostic>> byServer = diagnostics_.value(pathKey(path));
    if (isOpenInEditor(path)) {
        byServer.removeIf([](const auto& entry) { return entry.key().endsWith(QLatin1StringView(kProjectSuffix)); });
    }
    return mergeServerDiagnostics(byServer);
}

bool LspManager::isOpenInEditor(const QString& path) const {
    return std::any_of(clients_.cbegin(), clients_.cend(), [&path](const LspClient* client) { return client->hasOpenDocument(path); });
}

bool LspManager::checksWholeProject() {
    return openSettings()->value(QLatin1StringView(kWholeProjectKey), false).toBool();
}

void LspManager::setChecksWholeProject(bool enabled) {
    if (enabled == checksWholeProject()) {
        return;
    }
    openSettings()->setValue(QLatin1StringView(kWholeProjectKey), enabled);
    restartAll();
    if (enabled) {
        // 還沒開過 Python 檔也要開始檢查 / Start checking even before a Python file was opened.
        clientFor(QStringLiteral("python"));
    }
}

void LspManager::reportFileChanges(const ProjectChanges& changes) {
    const QJsonArray events = fileEvents(project_.root(), changes);
    for (LspClient* client : std::as_const(clients_)) {
        client->reportFileChanges(events);
    }
    for (const QList<ExtraServer>& servers : std::as_const(extras_)) {
        for (const ExtraServer& server : servers) {
            server.client->reportFileChanges(events);
        }
    }
}

void LspManager::watchWholeProject(LspClient* client, const QString& serverKey) {
    if (!checksWholeProject() || !WorkspaceDiagnostics::supportedBy(*client)) {
        return;
    }
    auto* watch = new WorkspaceDiagnostics(client, client);
    connect(watch, &WorkspaceDiagnostics::reported, this, [this, key = serverKey + QLatin1StringView(kProjectSuffix)](const QString& path, const QJsonArray& items) {
        storeDiagnostics(path, items, key);
    });
    watch->start();
}

void LspManager::clearProjectDiagnostics(const QString& serverKey) {
    const QString key = serverKey + QLatin1StringView(kProjectSuffix);
    const QStringList paths = diagnosticPaths_.values();
    for (const QString& path : paths) {
        const auto found = diagnostics_.constFind(pathKey(path));
        if (found != diagnostics_.cend() && found->contains(key)) {
            storeDiagnostics(path, {}, key);
        }
    }
}

QStringList LspManager::diagnosedPaths() const {
    return diagnosticPaths_.values();
}

QString LspManager::statusText() const {
    QStringList parts;
    for (auto it = clients_.cbegin(); it != clients_.cend(); ++it) {
        QString text = QStringLiteral("%1: %2%3").arg(it.key(), it.value()->serverName(),
                                                      it.value()->isReady() ? QString() : tr(" (starting)"));
        for (const ExtraServer& server : extras_.value(it.key())) {
            text += QStringLiteral(" + ") + server.client->serverName();
        }
        parts.append(text);
    }
    for (auto it = unavailable_.cbegin(); it != unavailable_.cend(); ++it) {
        parts.append(QStringLiteral("%1: %2").arg(it.key(), it.value()));
    }
    return parts.join(QStringLiteral("  |  "));
}

}  // namespace je
