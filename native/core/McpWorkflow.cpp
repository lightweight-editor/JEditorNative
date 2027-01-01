#include "core/McpWorkflow.h"

#include "core/HandoffPackage.h"
#include "core/LspTypes.h"
#include "core/McpProtocol.h"
#include "core/ProcessList.h"
#include "core/ProjectLayout.h"
#include "core/Settings.h"
#include "core/SharedDirectory.h"
#include "core/WorkerPools.h"
#include "core/WorkflowFormat.h"
#include "core/WorkflowSensitive.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSharedMemory>
#include <QThreadPool>
#include <QUuid>
#include <QtConcurrentRun>

#include <limits>
#include <utility>

namespace je {

namespace {

constexpr int kMaxNote = 200;
constexpr int kMaxFileBytes = 256 * 1024;
constexpr int kLockMs = 500;
constexpr int kMaxSeconds = WorkflowShare::kMaxMinutes * 60;
constexpr uchar kPending = 0;
constexpr uchar kActive = 1;
constexpr uchar kRevoked = 2;
static_assert(std::atomic_ref<uchar>::is_always_lock_free);

bool uuid(const QString& text) {
    const auto id = QUuid::fromString(text);
    return !id.isNull() && id.toString(QUuid::WithoutBraces) == text;
}

QString idPattern() {
    return QStringLiteral("[a-z][a-z0-9-]{0,%1}").arg(WorkflowLimits::kId - 1);
}

bool valid(const QString& runId, const WorkflowSummary& summary, const QDateTime& expires) {
    static const QRegularExpression id(QRegularExpression::anchoredPattern(idPattern()));
    static const QRegularExpression version(QStringLiteral(R"(\A[a-f0-9]{64}\z)"));
    const auto now = QDateTime::currentDateTimeUtc();
    if (!uuid(runId) || !uuid(summary.attemptId) || !id.match(summary.stepId).hasMatch() || workflowSensitive(summary.stepId)
        || !version.match(summary.version).hasMatch() || summary.items.isEmpty() || summary.items.size() > WorkflowLimits::kCriteria + 1
        || !expires.isValid() || expires <= now || expires > now.addSecs(kMaxSeconds)) {
        return false;
    }
    QSet<QString> seen;
    for (const auto& item : summary.items) {
        if ((item.id != "@goal" && !id.match(item.id).hasMatch()) || workflowSensitive(item.id) || seen.contains(item.id)
            || item.text.isEmpty() || workflowShareText(item.text) != item.text) {
            return false;
        }
        seen.insert(item.id);
    }
    return seen.size() <= WorkflowLimits::kCriteria || seen.contains(QStringLiteral("@goal"));
}

QString digest(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

struct Location {
    QString root;
    QString project;
    QString file;

    bool allowed() const {
        if (file.isEmpty()) return false;
        const auto settings = openSettings();
        const auto level = mcpAccessFromName(settings->value(projectKey(root, "mcpAccess")).toString());
        return level >= McpAccess::Read && settings->status() == QSettings::NoError;
    }
};

Location location(const QString& root, bool create) {
    const auto folder = QFileInfo(root).canonicalFilePath();
    if (!QDir::isAbsolutePath(root) || folder.isEmpty() || !QFileInfo(folder).isDir() || pathKey(folder) != pathKey(root)) return {};
    const auto config = configDirectory();
    if (isInFolder(pathKey(config), pathKey(folder)) || (create && !ensureSharedDirectory(config))) return {};
    const auto base = QFileInfo(config).canonicalFilePath();
    if (base.isEmpty() || isInFolder(pathKey(base), pathKey(folder))) return {};
    const auto directory = QDir(base).filePath(QStringLiteral("workflow-shares"));
    if (create && !ensureSharedDirectory(directory)) return {};
    if (pathKey(QFileInfo(directory).canonicalFilePath()) != pathKey(directory)) return {};
    const auto project = digest(pathKey(folder).toUtf8());
    return {folder, project, QDir(directory).filePath(project + QStringLiteral(".json"))};
}

QJsonObject consent(const Location& target, const QString& runId, const WorkflowSummary& summary, const QDateTime& expires) {
    const auto owner = QCoreApplication::applicationPid();
    const auto began = processUse(owner).started;
    if (!began.isValid()) return {};
    QJsonArray items;
    for (const auto& item : summary.items) items.append(QJsonObject{{"id", item.id}, {"text", item.text}});
    return {{"project", target.project}, {"owner", owner}, {"started", began.toMSecsSinceEpoch()}, {"run_id", runId},
            {"share_id", QUuid::createUuid().toString(QUuid::WithoutBraces)}, {"step_id", summary.stepId},
            {"version", summary.version}, {"attempt_id", summary.attemptId}, {"expires_at", expires.toUTC().toString(Qt::ISODateWithMs)}, {"items", items}};
}

QByteArray encoded(const QJsonObject& object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QJsonObject read(const QString& path) {
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || info.isSymLink() || info.size() > kMaxFileBytes || !file.open(QIODevice::ReadOnly)) return {};
    const auto bytes = file.read(kMaxFileBytes + 1);
    if (!file.atEnd() || file.error() != QFileDevice::NoError || bytes.size() > kMaxFileBytes) return {};
    const auto object = QJsonDocument::fromJson(bytes).object();
    return object.size() == 2 && object.value("reports").isObject() && encoded(object) == bytes ? object : QJsonObject();
}

bool save(const QString& path, const QJsonObject& data, const std::function<bool()>& mayCommit) {
    const auto bytes = encoded(data);
    QSaveFile file(path);
    return bytes.size() <= kMaxFileBytes && !QFileInfo(path).isSymLink() && file.open(QIODevice::WriteOnly)
           && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
           && file.write(bytes) == bytes.size() && mayCommit() && file.commit();
}

QString markerKey(const Location& target, const QJsonObject& grant) {
    return QStringLiteral("jeditor-workflow-") + digest(pathKey(target.file).toUtf8() + '\0' + encoded(grant));
}

bool current(const Location& target, const QJsonObject& grant, bool includePending = false) {
    if (grant.value("project") != target.project) return false;
    const auto expires = QDateTime::fromString(grant.value("expires_at").toString(), Qt::ISODateWithMs);
    if (!expires.isValid() || expires <= QDateTime::currentDateTimeUtc()) return false;
    QSharedMemory marker(markerKey(target, grant));
    if (!marker.attach(QSharedMemory::ReadOnly)) return false;
    const auto owner = grant.value("owner").toInteger();
    if (owner <= 0 || owner > std::numeric_limits<int>::max()) return false;
    const auto began = processUse(owner).started;
    if (!began.isValid() || began.toMSecsSinceEpoch() != grant.value("started").toInteger()) return false;
    const auto state = std::atomic_ref(*static_cast<uchar*>(marker.data())).load();
    return state == kActive || (includePending && state == kPending);
}

bool validReport(const QJsonObject& report) {
    const auto status = report.value("status").toString();
    const auto note = report.value("note").toString();
    return report.size() == 3 && report.value("revision").toInt() > 0 && report.value("note").isString()
           && (status == "working" || status == "blocked" || status == "ready_for_review")
           && note.size() <= kMaxNote * 2 && note.toUcs4().size() <= kMaxNote && (note.isEmpty() || workflowShareText(note) == note);
}

bool validReports(const QJsonObject& grant, const QJsonObject& reports) {
    auto remaining = reports.size();
    for (const auto item : grant.value("items").toArray()) {
        const auto entry = reports.value(item.toObject().value("id").toString());
        if (entry.isUndefined()) continue;
        if (!validReport(entry.toObject())) return false;
        --remaining;
    }
    return remaining == 0;
}

QJsonObject result(const QJsonObject& data) {
    auto reply = mcpTextResult(QString::fromUtf8(encoded(data)));
    reply.insert("structuredContent", data);
    return reply;
}

QJsonObject sharedStep(const QJsonObject& grant, const QJsonObject& reports) {
    QJsonObject step;
    for (const char* key : {"step_id", "version", "attempt_id", "share_id", "expires_at"}) step.insert(key, grant.value(key));
    QJsonArray items;
    for (const auto entry : grant.value("items").toArray()) {
        const auto item = entry.toObject();
        const auto id = item.value("id").toString();
        items.append(QJsonObject{{"id", id}, {"text", item.value("text")}, {"revision", reports.value(id).toObject().value("revision").toInt()}});
    }
    step.insert("items", items);
    return result(step);
}

QJsonObject unavailable() {
    return mcpTextResult(QStringLiteral("No current workflow step is shared for this project."), true);
}

bool matches(const QJsonObject& grant, const QJsonObject& arguments) {
    for (const char* key : {"step_id", "version", "attempt_id", "share_id"}) {
        if (grant.value(key) != arguments.value(key)) return false;
    }
    for (const auto entry : grant.value("items").toArray()) {
        if (entry.toObject().value("id") == arguments.value("item_id")) return true;
    }
    return false;
}

QJsonObject record(const Location& target, const QJsonObject& grant, QJsonObject reports,
                   const QJsonObject& arguments, const std::atomic_bool* cancel) {
    if (!matches(grant, arguments)) return unavailable();
    const auto item = arguments.value("item_id").toString();
    const auto revision = arguments.value("revision").toInt(-1);
    if (revision < 0 || revision == std::numeric_limits<int>::max()) return unavailable();
    const QJsonObject update{{"revision", revision + 1}, {"status", arguments.value("status")}, {"note", arguments.value("note").toString()}};
    if (!validReport(update)) return mcpTextResult(QStringLiteral("Check the progress status and remove sensitive or multiline text."), true);
    const auto previous = reports.value(item).toObject();
    if (previous != update) {
        if (previous.value("revision").toInt() != revision) {
            return mcpTextResult(QStringLiteral("A different report was received. Check with the reviewer before sending another update."), true);
        }
        const auto unchanged = [&, before = reports] {
            const auto saved = read(target.file);
            return saved.value("grant") == grant && saved.value("reports") == before && target.allowed()
                   && current(target, grant) && (!cancel || !cancel->load());
        };
        reports.insert(item, update);
        if (!save(target.file, {{"grant", grant}, {"reports", reports}}, unchanged)) {
            return mcpTextResult(QStringLiteral("Progress could not be saved. Retry with the same arguments."), true);
        }
    }
    return result({{"item_id", item}, {"revision", revision + 1}, {"status", update.value("status")}});
}

QJsonObject handle(const QString& root, const QString& name, const QJsonObject& arguments, const std::atomic_bool* cancel) {
    const auto target = location(root, false);
    if (target.file.isEmpty() || !QFileInfo::exists(target.file)) return unavailable();
    QLockFile lock(target.file + QStringLiteral(".lock"));
    if (!lock.tryLock(kLockMs)) return mcpTextResult(QStringLiteral("The workflow step is busy. Retry with the same arguments."), true);
    const auto data = read(target.file);
    const auto grant = data.value("grant").toObject();
    const auto reports = data.value("reports").toObject();
    if ((cancel && cancel->load()) || !target.allowed() || !current(target, grant) || !validReports(grant, reports)) return unavailable();
    return name == "get_workflow_step" ? sharedStep(grant, reports) : record(target, grant, reports, arguments, cancel);
}

}  // namespace

QString workflowShareText(QString text) {
    static const QRegularExpression input(QStringLiteral(R"(\{\{input\.%1\}\})").arg(idPattern()));
    static const QRegularExpression local(QStringLiteral(R"j([A-Za-z]:[\\/]|\\\\|(?:^|[\s=\x60\p{P}\p{Z}])(?:~|\.{1,2})?[\\/])j"
                                                       R"j(|file://|\$[A-Za-z_{]|%[A-Za-z_]\w*%|\{\{|\}\})j"),
                                          QRegularExpression::CaseInsensitiveOption);
    if (text.size() > WorkflowLimits::kText * 2 || !handoffFormat::safeText(text) || text.toUcs4().size() > WorkflowLimits::kText || text.trimmed().isEmpty()) return {};
    text.replace(input, QStringLiteral("[input]"));
    return workflowSensitive(text) || text.contains(local) ? QString() : text;
}

// 開關綁定摘要及設定目錄，複製檔案不能繼承授權。撤回不必等磁碟。
// Only the switch uses shared memory. Binding it to the snapshot and settings path prevents a copied file inheriting consent.
struct WorkflowShare::Lease {
    Location target;
    QJsonObject grant;
    QSharedMemory marker;
    uchar* flag = nullptr;
    QDateTime expires;

    Lease(Location destination, QJsonObject fields, const QDateTime& until)
        : target(std::move(destination)), grant(std::move(fields)), marker(markerKey(target, grant)), expires(until) {}
};

WorkflowShare::WorkflowShare(std::unique_ptr<Lease> lease) : lease_(std::move(lease)) {}

WorkflowShare::~WorkflowShare() {
    const auto& path = lease_->target.file;
    QLockFile lock(path + QStringLiteral(".lock"));
    if (lock.tryLock(kLockMs) && read(path).value("grant") == lease_->grant) QFile::remove(path);
}

std::shared_ptr<WorkflowShare> WorkflowShare::prepare(const QString& root, const QString& runId, const WorkflowSummary& summary, const QDateTime& expires) {
    if (!valid(runId, summary, expires)) return {};
    const auto target = location(root, true);
    if (!target.allowed()) return {};
    const auto grant = consent(target, runId, summary, expires);
    if (grant.isEmpty()) return {};
    QLockFile lock(target.file + QStringLiteral(".lock"));
    if (!lock.tryLock(kLockMs) || current(target, read(target.file).value("grant").toObject(), true)) return {};
    auto lease = std::make_unique<Lease>(target, grant, expires);
    if (!lease->marker.create(1)) return {};
    lease->flag = static_cast<uchar*>(lease->marker.data());
    std::atomic_ref(*lease->flag).store(kPending);
    lease->marker.moveToThread(nullptr);
    if (!save(target.file, {{"grant", grant}, {"reports", QJsonObject()}}, [&] { return target.allowed(); })) return {};
    return std::shared_ptr<WorkflowShare>(new WorkflowShare(std::move(lease)), [](WorkflowShare* share) {
        share->revoke();
        static auto* pool = createWorkerPool(1, QThread::InheritPriority, PendingWork::Finish);
        pool->start([share] { delete share; });
    });
}

bool WorkflowShare::activate() {
    auto expected = kPending;
    return lease_->expires > QDateTime::currentDateTimeUtc() && std::atomic_ref(*lease_->flag).compare_exchange_strong(expected, kActive);
}

void WorkflowShare::revoke() {
    std::atomic_ref(*lease_->flag).store(kRevoked);
}

std::optional<QList<WorkflowProgress>> WorkflowShare::progress() const {
    const auto& target = lease_->target;
    const auto data = read(target.file);
    const auto reports = data.value("reports").toObject();
    if (data.value("grant") != lease_->grant || !target.allowed() || !current(target, lease_->grant)
        || !validReports(lease_->grant, reports)) return std::nullopt;
    QList<WorkflowProgress> rows;
    for (const auto item : lease_->grant.value("items").toArray()) {
        const auto key = item.toObject().value("id").toString();
        const auto row = reports.value(key).toObject();
        if (!row.isEmpty()) rows.append({key, row.value("revision").toInt(), row.value("status").toString(), row.value("note").toString()});
    }
    return rows;
}

bool isMcpWorkflowTool(const QString& name) {
    return name == "get_workflow_step" || name == "report_workflow_progress";
}

void answerMcpWorkflow(QObject* context, const QString& root, const QString& name, const QJsonObject& arguments,
                       std::function<void(const QJsonObject&)> reply, std::shared_ptr<std::atomic_bool> cancel) {
    auto* watcher = new QFutureWatcher<QJsonObject>(context);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, reply = std::move(reply)] {
        watcher->deleteLater();
        reply(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([root, name, arguments, cancel] { return handle(root, name, arguments, cancel.get()); }));
}

}  // namespace je
