#include "app/HeadlessMcp.h"

#include "app/HeadlessCode.h"
#include "app/HeadlessRun.h"
#include "core/Checkpoints.h"
#include "core/FileIndex.h"
#include "core/McpFiles.h"
#include "core/McpReview.h"
#include "core/McpWorkflow.h"
#include "core/Once.h"
#include "core/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kMaxPending = 32;
constexpr int kTimeoutMs = 60000;
constexpr int kDrainMs = 5000;
constexpr int kParseError = -32700;
constexpr int kBusy = -32000;

McpAccess permission(const QString& root, McpAccess requested) {
    const auto settings = openSettings();
    const auto key = projectKey(root, "mcpAccess");
    return settings->contains(key) ? std::min(requested, mcpAccessFromName(settings->value(key).toString())) : requested;
}

QJsonObject currentFile(const QStringList& open, int line) {
    if (open.isEmpty()) {
        return mcpTextResult(QStringLiteral("No editor is active."), true);
    }
    const QJsonObject state{{"path", open.last()}, {"line", line}, {"column", 1}, {"selection", ""}};
    return mcpTextResult(QString::fromUtf8(QJsonDocument(state).toJson(QJsonDocument::Indented)));
}

QStringList scanSelectedRoot(const QString& root, const std::atomic_bool* cancel) {
    return scanProjectFiles(root, FileIndex::kFileLimit, cancel, ProjectLayout::load(root).excluded());
}

McpFileResult queryFiles(const QString& root, const QString& name, const QJsonObject& arguments, const std::shared_ptr<std::atomic_bool>& cancel) {
    if (arguments.contains("path")) {
        return readMcpFile(root, arguments.value("path").toString());
    }
    const auto files = scanSelectedRoot(root, cancel.get());
    return name == QLatin1String("list_files") ? listMcpFiles(files, arguments) : searchMcpFiles(root, files, {}, arguments, cancel.get());
}

}  // namespace

HeadlessMcp::HeadlessMcp(QString root, McpAccess access)
    : root_(std::move(root)), access_(access), checkpoints_(new CheckpointQueue(QDir(configDirectory()).filePath("checkpoints"), this)) {
    checkpoints_->setProject(root_, CheckpointQueue::Scope::ProjectOnly);
    const auto resolve = [root = root_](const QString& input) { return mcpDiskPath(root, input); };
    code_ = new HeadlessCode(root_, checkpoints_, resolve, this);
}

HeadlessMcp::~HeadlessMcp() {
    for (const auto& call : std::as_const(pending_)) {
        call.cancelled->store(true);
    }
}

void HeadlessMcp::receive(Transport transport, const QByteArray& line, const Reply& send) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError) {
        send(mcpError(QJsonValue::Null, kParseError, QStringLiteral("Parse error")));
        return;
    }
    const auto request = handleMcpMessage(document.object(), permission(root_, access_), false, McpMode::Headless);
    if (request.kind == McpDecision::Kind::Forward) {
        call(transport, request, send);
    } else {
        if (request.kind == McpDecision::Kind::Accepted && document["method"] == QLatin1String("notifications/cancelled")) {
            const Key key{transport, document["params"].toObject().value("requestId")};
            if (const auto pending = pending_.value(key); pending.reply) {
                pending.reply({});
            }
        }
        send(request.reply);
    }
}

void HeadlessMcp::call(Transport transport, const McpDecision& request, const Reply& send) {
    const auto required = mcpToolAccess(request.tool).value();
    const auto granted = permission(root_, access_);
    if (required > granted) {
        const auto reason = QStringLiteral("%1 needs the \"%2\" permission. This headless session allows \"%3\". Check --access and the project's MCP setting.")
                                .arg(request.tool, mcpAccessName(required), mcpAccessName(granted));
        send(mcpResult(request.id, mcpTextResult(reason, true)));
        return;
    }
    const Key key{transport, request.id};
    if (pending_.contains(key)) {
        send(mcpError(request.id, -32600, QStringLiteral("Request id already in use.")));
        return;
    }
    if (pending_.size() >= kMaxPending) {
        send(mcpError(request.id, kBusy, QStringLiteral("Too many pending tool calls.")));
        return;
    }
    auto* deadline = new QTimer(this);
    const auto reply = once<const QJsonObject&>([this, deadline, send, key](const QJsonObject& result) {
        deadline->deleteLater();
        pending_.take(key).cancelled->store(true);
        if (!result.isEmpty()) {
            send(mcpResult(key.second, result));
        } else if (key.first == Transport::Http) {
            send(mcpError(key.second, -32800, QStringLiteral("Request cancelled.")));
        }
        exitIfIdle();
    });
    connect(deadline, &QTimer::timeout, this, [reply] { reply(mcpTextResult(QStringLiteral("Tool call timed out."), true)); });
    deadline->start(kTimeoutMs);
    const Call active{std::make_shared<std::atomic_bool>(false), reply};
    pending_.insert(key, active);
    dispatch(request.tool, request.arguments, active);
}

void HeadlessMcp::dispatch(const QString& name, QJsonObject arguments, const Call& call) {
    const auto& reply = call.reply;
    if (arguments.contains("path")) {
        const auto path = mcpDiskPath(root_, arguments.value("path").toString());
        if (path.isEmpty() || !QFileInfo(path).isFile()) {
            reply(mcpTextResult(QStringLiteral("The path is outside the project or is not a file."), true));
            return;
        }
        arguments.insert("path", path);
    }
    const auto mayWrite = [root = root_, access = access_, cancel = call.cancelled] {
        return !cancel->load() && permission(root, access) == McpAccess::Change;
    };
    if (name == QLatin1String("get_open_files")) {
        QStringList lines;
        for (const auto& path : std::as_const(open_)) {
            lines.append((path == open_.last() ? QStringLiteral("* ") : QStringLiteral("  ")) + path);
        }
        reply(mcpTextResult(lines.isEmpty() ? QStringLiteral("No files are open.") : lines.join(u'\n')));
    } else if (name == QLatin1String("get_current_editor")) {
        reply(currentFile(open_, line_));
    } else if (isMcpWorkflowTool(name)) {
        answerMcpWorkflow(this, root_, name, arguments, reply, call.cancelled);
    } else if (name == QLatin1String("get_review_comments") || name == QLatin1String("resolve_review_comment") || name == QLatin1String("report_progress")) {
        review(name, arguments, call);
    } else if (name == QLatin1String("read_file") || name == QLatin1String("open_file") || name == QLatin1String("list_files") || name == QLatin1String("search_text")) {
        files(name, arguments, call);
    } else if (!code_->answer(name, arguments, reply, mayWrite)) {
        if (!runs_) {
            runs_ = new HeadlessRun(root_, [root = root_](const QString& path) { return mcpDiskPath(root, path); }, this);
        }
        if (!runs_->answer(name, arguments, reply)) {
            reply(mcpTextResult(QStringLiteral("Unsupported headless tool."), true));
        }
    }
}

void HeadlessMcp::files(const QString& name, const QJsonObject& arguments, const Call& call) {
    auto* watcher = new QFutureWatcher<McpFileResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, name, arguments, call] {
        watcher->deleteLater();
        if (call.cancelled->load()) {
            return;
        }
        const auto& reply = call.reply;
        const auto result = watcher->result();
        if (name != QLatin1String("open_file") || result.error) {
            reply(mcpTextResult(result.text, result.error));
            return;
        }
        const auto path = arguments.value("path").toString();
        open_.removeAll(path);
        open_.append(path);
        line_ = std::min(arguments.value("line").toInt(1), static_cast<int>(result.text.count(u'\n')) + 1);
        reply(mcpTextResult(QStringLiteral("Opened ") + path));
    });
    watcher->setFuture(QtConcurrent::run(&queryFiles, root_, name, arguments, call.cancelled));
}

void HeadlessMcp::review(const QString& name, const QJsonObject& arguments, const Call& call) {
    auto result = std::make_shared<QJsonObject>();
    checkpoints_->run(this, [root = root_, access = access_, cancel = call.cancelled, result, name, arguments](const CheckpointStore& store, const QString& error) {
        if (cancel->load() || permission(root, access) < McpAccess::Read) {
            *result = mcpTextResult(QStringLiteral("Review access cancelled."), true);
        } else if (!store.isValid() || store.git.root != root) {
            *result = mcpTextResult(error.isEmpty() ? QStringLiteral("No review store for this project.") : error, true);
        } else {
            *result = mcpDiskReview(store, name, arguments);
        }
    }, [reply = call.reply, result] { reply(*result); });
}

void HeadlessMcp::close() {
    const auto drained = [this] {
        stopped_ = true;
        exitIfIdle();
        QTimer::singleShot(kDrainMs, this, [] { QCoreApplication::exit(0); });
    };
    if (runs_) {
        runs_->shutdown(drained);
    } else {
        drained();
    }
}

void HeadlessMcp::exitIfIdle() {
    if (stopped_ && pending_.isEmpty()) {
        QCoreApplication::exit(0);
    }
}

}  // namespace je
