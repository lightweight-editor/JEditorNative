#include "ui/LspManager.h"

#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/LspClient.h"
#include "core/Settings.h"

#include <QFileInfo>

namespace je {

LspManager::LspManager(QObject* parent) : QObject(parent) {}

LspManager::~LspManager() {
    // 子物件會在 QObject 解構時刪掉；這裡只是讓順序明確 / Children go with QObject; this only makes the order explicit.
    for (LspClient* client : std::as_const(clients_)) {
        delete client;
    }
    clients_.clear();
}

void LspManager::setProjectRoot(const QString& root) {
    if (root == root_) {
        return;
    }
    stopAll();
    root_ = root;
    unavailable_.clear();
    const QStringList paths = diagnosticPaths_.values();
    diagnostics_.clear();
    diagnosticPaths_.clear();
    for (const QString& path : paths) {
        emit diagnosticsChanged(path);
    }
    emit statusChanged(statusText());
}

void LspManager::stopAll() {
    for (LspClient* client : std::as_const(clients_)) {
        client->disconnect(this);
        client->stop();
        client->deleteLater();
    }
    clients_.clear();
}

void LspManager::restartAll() {
    stopAll();
    unavailable_.clear();
    emit statusChanged(statusText());
}

QStringList LspManager::resolveCommand(const QString& languageId) const {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QStringList override = serverOverride(*settings, languageId);
    const QStringList searchDirs = virtualEnvBinDirs(root_);
    const ProgramFinder finder = [&searchDirs](const QString& program) { return findProgram(program, searchDirs); };
    if (!override.isEmpty()) {
        return resolveServerCommand({override}, finder);
    }
    return resolveServerCommand(defaultServerCandidates(languageId), finder);
}

LspClient* LspManager::clientFor(const QString& languageId) {
    if (languageId.isEmpty() || root_.isEmpty()) {
        return nullptr;
    }
    if (LspClient* existing = clients_.value(languageId)) {
        return existing;
    }
    if (unavailable_.contains(languageId)) {
        return nullptr;
    }
    const QStringList command = resolveCommand(languageId);
    if (command.isEmpty()) {
        unavailable_.insert(languageId, tr("no language server found"));
        emit statusChanged(statusText());
        return nullptr;
    }
    auto* client = new LspClient(this);
    connect(client, &LspClient::logMessage, this, &LspManager::log);
    connect(client, &LspClient::workspaceEditRequested, this, &LspManager::workspaceEditRequested);
    connect(client, &LspClient::ready, this, [this] { emit statusChanged(statusText()); });
    connect(client, &LspClient::diagnosticsPublished, this, [this](const QString& path, const QJsonArray& array) {
        const QString key = pathKey(path);
        const QList<Diagnostic> parsed = parseDiagnostics(array);
        if (parsed.isEmpty()) {
            diagnostics_.remove(key);
            diagnosticPaths_.remove(key);
        } else {
            diagnostics_.insert(key, parsed);
            diagnosticPaths_.insert(key, path);
        }
        emit diagnosticsChanged(path);
    });
    connect(client, &LspClient::stopped, this, [this, languageId, client](bool crashed) {
        if (clients_.value(languageId) != client) {
            return;
        }
        clients_.remove(languageId);
        client->deleteLater();
        if (crashed) {
            // 當掉的伺服器不自動重啟，免得一直循環；用「重新啟動語言伺服器」重試
            // A crashed server is not restarted automatically, to avoid a loop; Restart Language Servers retries.
            unavailable_.insert(languageId, tr("server stopped"));
            emit log(tr("%1 language server stopped unexpectedly").arg(languageId));
        }
        emit statusChanged(statusText());
    });
    if (!client->start(command, root_)) {
        delete client;
        unavailable_.insert(languageId, tr("could not start %1").arg(QFileInfo(command.first()).fileName()));
        emit statusChanged(statusText());
        return nullptr;
    }
    clients_.insert(languageId, client);
    emit log(tr("Started %1 for %2").arg(command.join(u' '), languageId));
    emit statusChanged(statusText());
    emit clientStarted(languageId, client);
    return client;
}

QList<Diagnostic> LspManager::diagnostics(const QString& path) const {
    return diagnostics_.value(pathKey(path));
}

QStringList LspManager::diagnosedPaths() const {
    return diagnosticPaths_.values();
}

QString LspManager::statusText() const {
    QStringList parts;
    for (auto it = clients_.cbegin(); it != clients_.cend(); ++it) {
        parts.append(QStringLiteral("%1: %2%3").arg(it.key(), it.value()->serverName(),
                                                    it.value()->isReady() ? QString() : tr(" (starting)")));
    }
    for (auto it = unavailable_.cbegin(); it != unavailable_.cend(); ++it) {
        parts.append(QStringLiteral("%1: %2").arg(it.key(), it.value()));
    }
    return parts.join(QStringLiteral("  |  "));
}

}  // namespace je
