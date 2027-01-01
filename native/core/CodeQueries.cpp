#include "core/CodeQueries.h"

#include "core/FileIndex.h"
#include "core/LanguageServers.h"
#include "core/LspClient.h"
#include "core/LspManager.h"
#include "core/Once.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QTimer>
#include <QtConcurrentRun>

#include <memory>
#include <optional>
#include <utility>

namespace je {

namespace {

constexpr int kReadyMs = 20000;
constexpr int kIndexGraceMs = 3000;
constexpr int kAnswerMs = 20000;
// 一次工具呼叫最多 60 秒，留時間把已有的結果送回去 / A tool call may take 60 seconds; leave time to send what there is.
constexpr int kBatchMs = 45000;
constexpr int kParallelFiles = 4;
constexpr qint64 kMaxBytes = 4LL * 1024 * 1024;
constexpr int kMaxAttempts = 5;
constexpr int kRetryMs = 200;
// LSP 的錯誤碼：內容改了，或伺服器要求重問 / LSP error codes: the content changed, or the server asks to be asked again.
constexpr int kContentModified = -32801;
constexpr int kServerCancelled = -32802;

struct FileText {
    QString text;
    QString error;
};

FileText readFile(const QString& path, const std::function<QString(const QString&)>& resolve) {
    QFile file(resolve ? resolve(path) : path);
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly)) {
        return {{}, QStringLiteral("The file cannot be read.")};
    }
    if (file.size() > kMaxBytes) {
        return {{}, QStringLiteral("The file is too large to analyse.")};
    }
    const auto bytes = file.read(kMaxBytes + 1);
    if (file.error() != QFile::NoError || bytes.size() > kMaxBytes || bytes.contains('\0')) {
        return {{}, QStringLiteral("The file cannot be read as text.")};
    }
    return {QString::fromUtf8(bytes), {}};
}

}  // namespace

CodeQueries::CodeQueries(LspManager* lsp, FileIndex* index, Hooks hooks, QObject* parent)
    : QObject(parent), lsp_(lsp), index_(index), hooks_(std::move(hooks)) {}

QString CodeQueries::root() const {
    return index_->root();
}

QHash<QString, QString> CodeQueries::buffers() const {
    return hooks_.buffers ? hooks_.buffers() : QHash<QString, QString>();
}

void CodeQueries::whenReady(LspClient* client, std::function<void(bool)> ready) {
    if (auto found = waitingForServer_.find(client); found != waitingForServer_.end()) {
        found->append(std::move(ready));
        return;
    }
    if (client->isReady()) {
        ready(true);
        return;
    }
    waitingForServer_[client].append(std::move(ready));
    auto* waiting = new QObject(this);
    const auto settle = once<bool>([this, waiting, client](bool ok) {
        waiting->deleteLater();
        const auto callbacks = waitingForServer_.take(client);
        for (const auto& callback : callbacks) {
            callback(ok);
        }
    });
    connect(client, &LspClient::ready, waiting, [client, waiting, settle] {
        if (client->serverName() != QLatin1String("basedpyright")) {
            settle(true);
            return;
        }
        // basedpyright 列舉完專案檔案前，跨檔重新命名可能漏掉尚未追蹤的檔案。
        // Cross-file rename can miss untracked files until basedpyright finishes enumerating the project.
        connect(client, &LspClient::logMessage, waiting, [settle](const QString& text) {
            if (text.startsWith(QLatin1String("Found ")) && text.contains(QLatin1String("source file"))) {
                settle(true);
            }
        });
        QTimer::singleShot(kIndexGraceMs, waiting, [settle] { settle(true); });
    });
    connect(client, &LspClient::stopped, waiting, [settle] { settle(false); });
    connect(client, &QObject::destroyed, waiting, [settle] { settle(false); });
    QTimer::singleShot(kReadyMs, waiting, [settle] { settle(false); });
}

void CodeQueries::readText(const QString& path, std::function<void(const QString&, const QString&)> ready) {
    const auto texts = buffers();
    if (const auto open = texts.constFind(pathKey(path)); open != texts.cend()) {
        ready(*open, {});
        return;
    }
    auto* watcher = new QFutureWatcher<FileText>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, ready = std::move(ready)] {
        watcher->deleteLater();
        const FileText file = watcher->result();
        ready(file.text, file.error);
    });
    watcher->setFuture(QtConcurrent::run(&readFile, path, hooks_.resolveOnDisk));
}

void CodeQueries::open(const QString& path, std::function<void(const Document&)> ready) {
    const QString language = languageIdForPath(path);
    LspClient* client = lsp_->clientFor(language);
    if (client == nullptr) {
        ready({{}, {}, QStringLiteral("No language server is available for %1.").arg(QFileInfo(path).fileName())});
        return;
    }
    const bool justStarted = !client->isReady();
    whenReady(client, [this, client = QPointer<LspClient>(client), path, justStarted, ready = std::move(ready)](bool ok) {
        if (!ok || !client) {
            ready({{}, {}, QStringLiteral("The language server did not start.")});
            return;
        }
        // 先讓伺服器知道磁碟上變了什麼，再讀內容 / Tell the server what changed on disk before reading the content.
        index_->detectChanges(this, [this, client, path, justStarted, ready] {
            readText(path, [client, justStarted, ready](const QString& text, const QString& error) { ready({client, text, error, justStarted}); });
        });
    });
}

void CodeQueries::ask(const QString& path, const QString& method, const QString& provider, MakeParams params, std::function<void(const Answer&)> ready) {
    open(path, [=, this, params = std::move(params), ready = once<const Answer&>(std::move(ready))](const Document& document) {
        const QPointer<LspClient> client = document.client;
        QString error = document.error;
        if (error.isEmpty() && (!client || !client->supports(provider))) {
            error = QStringLiteral("The language server for this file does not support this.");
        }
        const QJsonObject request = error.isEmpty() ? params(document.text, &error) : QJsonObject();
        if (!error.isEmpty()) {
            ready({{}, error});
            return;
        }
        const int version = client->lend(path, languageIdForPath(path), document.text);
        const auto finish = [client, path, ready](const Answer& answer) {
            if (client) {
                client->giveBack(path);
            }
            ready(answer);
        };
        const auto settle = once<const Answer&>(finish);
        client->request(method, request, this, [settle, justStarted = document.justStarted, source = Snapshot{path, document.text, version}]
                        (const QJsonValue& result, const QJsonObject& failure) {
            settle({result, failure.isEmpty() ? QString() : QStringLiteral("The language server refused: ") + failure.value("message").toString(), justStarted, source});
        });
        QTimer::singleShot(kAnswerMs, this, [settle] { settle({{}, QStringLiteral("The language server did not answer in time. Ask again later.")}); });
    });
}

// ---- 問題 / Problems ----

struct CodeQueries::Batch {
    QStringList waiting;
    QList<Problems> done;
    int running = 0;
    std::function<void(const QList<Problems>&)> ready;
};

void CodeQueries::problems(const QStringList& paths, std::function<void(const QList<Problems>&)> ready) {
    auto batch = std::make_shared<Batch>();
    batch->waiting = paths;
    batch->ready = std::move(ready);
    // 時間到就交出已有的，並說明哪些還沒檢查 / When time is up, hand over what there is and say what was not checked.
    QTimer::singleShot(kBatchMs, this, [pending = std::weak_ptr(batch), paths] {
        const auto active = pending.lock();
        if (!active || !active->ready) {
            return;
        }
        QStringList missing = paths;
        for (const Problems& file : std::as_const(active->done)) {
            missing.removeAll(file.path);
        }
        for (const QString& path : std::as_const(missing)) {
            active->done.append({path, {}, QStringLiteral("not checked in time"), {}});
        }
        active->waiting.clear();
        std::exchange(active->ready, nullptr)(active->done);
    });
    index_->detectChanges(this, [this, batch] {
        for (int i = 0; i < kParallelFiles; ++i) {
            checkNext(batch);
        }
    });
}

void CodeQueries::checkNext(const std::shared_ptr<Batch>& batch) {
    if (batch->waiting.isEmpty()) {
        if (batch->running == 0 && batch->ready) {
            std::exchange(batch->ready, nullptr)(batch->done);
        }
        return;
    }
    ++batch->running;
    check(batch->waiting.takeFirst(), [this, batch](const Problems& file) {
        --batch->running;
        if (batch->ready) {
            batch->done.append(file);
        }
        checkNext(batch);
    });
}

void CodeQueries::check(const QString& path, std::function<void(const Problems&)> ready) {
    const QString language = languageIdForPath(path);
    LspClient* primary = lsp_->clientFor(language);
    QList<QPointer<LspClient>> clients;
    if (primary != nullptr) {
        clients.append(primary);
    }
    for (const LspManager::ExtraServer& extra : lsp_->ensureExtraServers(language)) {
        clients.append(extra.client);
    }
    if (clients.isEmpty()) {
        ready({path, {}, QStringLiteral("no language server is available for it"), {}});
        return;
    }
    readText(path, [this, path, language, clients, ready = std::move(ready)](const QString& text, const QString& error) {
        if (!error.isEmpty()) {
            ready({path, {}, error, {}});
            return;
        }
        auto result = std::make_shared<Problems>(Problems{path, {}, {}, text});
        auto left = std::make_shared<qsizetype>(clients.size());
        for (const QPointer<LspClient>& client : clients) {
            const auto collect = [result, left, client, path, ready](const QList<Diagnostic>& items, const QString& unfinished) {
                if (client) {
                    client->giveBack(path);
                }
                result->items.append(items);
                if (!unfinished.isEmpty()) {
                    result->unfinished = unfinished;
                }
                if (--*left == 0) {
                    ready(*result);
                }
            };
            if (!client) {
                collect({}, QStringLiteral("a language server stopped"));
                continue;
            }
            whenReady(client, [this, client, path, language, text, collect](bool ok) {
                if (!ok || !client) {
                    collect({}, QStringLiteral("a language server did not start"));
                    return;
                }
                const bool pulls = client->supports(QStringLiteral("diagnosticProvider"));
                int version = client->lend(path, language, text);
                if (pulls) {
                    pull(client, path, 0, collect);
                    return;
                }
                // 只會主動送結果的伺服器：重送一次內容，等它對這一版的結果 / A server that only publishes: send the content once more
                // and wait for its result for that version.
                if (version == 0 && hooks_.resendText) {
                    version = hooks_.resendText(path, client);
                }
                waitForPush(client, path, version, collect);
            });
        }
    });
}

void CodeQueries::pull(const QPointer<LspClient>& client, const QString& path, int attempt, std::function<void(const QList<Diagnostic>&, const QString&)> ready) {
    if (!client || !client->isRunning()) {
        ready({}, QStringLiteral("a language server stopped"));
        return;
    }
    const auto settle = once<const QList<Diagnostic>&, const QString&>(std::move(ready));
    QJsonObject params{{"textDocument", QJsonObject{{"uri", pathToUri(path)}}}};
    if (const QJsonValue identifier = client->capabilities().value("diagnosticProvider").toObject().value("identifier"); identifier.isString()) {
        params.insert("identifier", identifier);
    }
    client->request("textDocument/diagnostic", params, this, [=, this](const QJsonValue& result, const QJsonObject& error) {
        const int code = error.value("code").toInt();
        if ((code == kContentModified || code == kServerCancelled) && attempt < kMaxAttempts) {
            QTimer::singleShot(kRetryMs, this, [=, this] { pull(client, path, attempt + 1, settle); });
        } else if (!error.isEmpty() || !result.toObject().value("items").isArray()) {
            settle({}, QStringLiteral("a language server could not check it"));
        } else {
            settle(parseDiagnostics(result.toObject().value("items").toArray()), {});
        }
    });
    QTimer::singleShot(kAnswerMs, this, [settle] { settle({}, QStringLiteral("a language server is still analysing")); });
}

void CodeQueries::waitForPush(LspClient* client, const QString& path, int version, std::function<void(const QList<Diagnostic>&, const QString&)> ready) {
    auto* waiting = new QObject(this);
    const auto settle = once<const QList<Diagnostic>&, const QString&>([waiting, ready = std::move(ready)](const QList<Diagnostic>& items, const QString& unfinished) {
        waiting->deleteLater();
        ready(items, unfinished);
    });
    connect(client, &LspClient::diagnosticsPublished, waiting, [settle, key = pathKey(path), version](const QString& published, const QJsonArray& items, int publishedVersion) {
        if (pathKey(published) == key && (publishedVersion < 0 || publishedVersion >= version)) {
            settle(parseDiagnostics(items), {});
        }
    });
    connect(client, &LspClient::stopped, waiting, [settle] { settle({}, QStringLiteral("a language server stopped")); });
    QTimer::singleShot(kAnswerMs, waiting, [settle] { settle({}, QStringLiteral("a language server is still analysing")); });
}

}  // namespace je
