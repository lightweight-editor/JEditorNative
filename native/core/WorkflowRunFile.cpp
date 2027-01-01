#include "core/WorkflowRunFile.h"

#include "core/Settings.h"
#include "core/SharedDirectory.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>

namespace je {

namespace {

constexpr auto kFormat = "jeditor-workflow-run/1";
constexpr qint64 kMaxBytes = 2 * 1024 * 1024;

QString tr(const char* text) {
    return QCoreApplication::translate("WorkflowRunFile", text);
}

bool validUuid(const QString& value) {
    const auto id = QUuid(value);
    return !id.isNull() && value == id.toString(QUuid::WithoutBraces);
}

QString folder(const QString& config, const QString& project) {
    return QDir(config).filePath(QStringLiteral("workflows/runs/") + projectGroup(project));
}

QString timeText(const QDateTime& time) {
    return time.toUTC().toString(Qt::ISODateWithMs);
}

QJsonObject encodeAttempt(const WorkflowAttempt& item) {
    const auto& result = item.result;
    QJsonObject object{{"id", item.id}, {"step", item.step}, {"action", static_cast<int>(item.action)},
                       {"tree", item.tree}, {"when", timeText(item.when)}, {"result", static_cast<int>(result.outcome)}};
    if (result.receipt) object.insert("receipt", result.receipt);
    if (!result.source.id.isEmpty()) {
        object.insert("source", result.source.id);
        object.insert("digest", QString::fromLatin1(result.source.digest.toHex()));
    }
    return object;
}

std::optional<WorkflowAttempt> parseAttempt(const QJsonObject& object) {
    const int action = object.value("action").toInt(-1);
    const int outcome = object.value("result").toInt(-1);
    if (action < 0 || action > static_cast<int>(WorkflowAction::Return) ||
        outcome < 0 || outcome > static_cast<int>(WorkflowOutcome::Unverified)) return {};
    WorkflowAttempt attempt{object.value("id").toString(), object.value("step").toString(),
                            static_cast<WorkflowAction>(action), object.value("tree").toString(),
                            QDateTime::fromString(object.value("when").toString(), Qt::ISODateWithMs), {}};
    attempt.result = {static_cast<WorkflowOutcome>(outcome), object.value("receipt").toInt(),
                      {object.value("source").toString(), QByteArray::fromHex(object.value("digest").toString().toLatin1())}};
    if (!validUuid(attempt.id) || !validAttempt(attempt)) return {};
    return attempt;
}

bool validHeader(const WorkflowRun& run) {
    static const QRegularExpression project(QStringLiteral(R"(\Aproject-[0-9a-f]{16}\z)"));
    static const QRegularExpression key(QStringLiteral(R"(\A[a-z][a-z0-9-]{0,47}\z)"));
    const bool accepted = run.status == WorkflowStatus::Accepted;
    return validUuid(run.id) && key.match(run.workflow).hasMatch() && project.match(run.project).hasMatch() &&
           run.digest.size() == 32 && run.created.isValid() && handoffFormat::validTree(run.initialTree) &&
           accepted == !run.acceptedTree.isEmpty() && handoffFormat::validTree(run.acceptedTree);
}

std::optional<QByteArray> read(const QString& path) {
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || info.size() > kMaxBytes) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto bytes = file.read(kMaxBytes + 1);
    if (bytes.size() > kMaxBytes || file.error() != QFileDevice::NoError || !file.atEnd()) return {};
    return bytes;
}

}  // namespace

QByteArray encodeWorkflowRun(const WorkflowRun& run) {
    QJsonArray attempts;
    for (const auto& item : run.attempts) attempts.append(encodeAttempt(item));
    QJsonObject object{{"format", kFormat}, {"id", run.id}, {"project", run.project}, {"workflow", run.workflow},
                       {"version", QString::fromLatin1(run.digest.toHex())}, {"created", timeText(run.created)},
                       {"state", static_cast<int>(run.status)}, {"accepted", run.acceptedTree}, {"attempts", attempts}};
    if (!run.initialTree.isEmpty()) object.insert("initial", run.initialTree);
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

std::optional<WorkflowRun> decodeWorkflowRun(const QByteArray& data) {
    if (data.isEmpty() || data.size() > kMaxBytes || !data.isValidUtf8()) return {};
    const auto obj = QJsonDocument::fromJson(data).object();
    const auto items = obj.value("attempts").toArray();
    const int state = obj.value("state").toInt(-1);
    if (obj.value("format") != kFormat || items.size() > WorkflowRun::kMaxAttempts ||
        state < 0 || state > static_cast<int>(WorkflowStatus::Accepted)) return {};
    WorkflowRun run{obj.value("id").toString(), obj.value("project").toString(), obj.value("workflow").toString(),
                    QByteArray::fromHex(obj.value("version").toString().toLatin1()),
                    QDateTime::fromString(obj.value("created").toString(), Qt::ISODateWithMs),
                    static_cast<WorkflowStatus>(state), obj.value("accepted").toString(), {}, obj.value("initial").toString()};
    if (!validHeader(run)) return {};
    QSet<QString> keys, pending;
    for (const auto& value : items) {
        auto entry = parseAttempt(value.toObject());
        if (!entry || keys.contains(entry->id) || pending.contains(entry->step)) return {};
        keys.insert(entry->id);
        if (entry->result.outcome == WorkflowOutcome::Pending) pending.insert(entry->step);
        run.attempts.append(std::move(*entry));
    }
    if (!pending.isEmpty() && (run.status == WorkflowStatus::Cancelled || run.status == WorkflowStatus::Accepted)) return {};
    if (encodeWorkflowRun(run) != data) return {};
    return run;
}

WorkflowRunFile::WorkflowRunFile(QString config, const QString& project, const QString& runId)
    : project_(projectGroup(project)), id_(runId) {
    if (!config.isEmpty() && !project.isEmpty() && validUuid(id_)) {
        path_ = QDir(folder(config, project)).filePath(id_ + QStringLiteral(".json"));
    }
}

WorkflowRunFile::~WorkflowRunFile() = default;

QList<WorkflowListing> WorkflowRunFile::list(const QString& config, const QString& project) {
    QList<WorkflowListing> rows;
    if (config.isEmpty() || project.isEmpty()) return rows;
    QDir dir(folder(config, project));
    const auto files = dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const auto& file : files) {
        const auto id = file.completeBaseName();
        if (!validUuid(id)) continue;
        WorkflowListing row;
        row.run = id;
        row.modified = file.lastModified();
        const auto data = read(file.absoluteFilePath());
        if (const auto run = data ? decodeWorkflowRun(*data) : std::nullopt;
            run && run->id == id && run->project == projectGroup(project)) {
            row.readable = true;
            row.workflow = run->workflow;
            row.digest = run->digest;
            row.status = run->status;
            row.attempts = static_cast<int>(run->attempts.size());
            for (const auto& item : run->attempts) {
                if (item.result.outcome == WorkflowOutcome::Pending) ++row.unresolved;
            }
        }
        rows.append(row);
    }
    return rows;
}

bool WorkflowRunFile::writable() const {
    return lock_ && lock_->isLocked();
}

bool WorkflowRunFile::lock() {
    if (path_.isEmpty()) return false;
    if (writable()) return true;
    lock_ = std::make_unique<QLockFile>(path_ + QStringLiteral(".lock"));
    lock_->setStaleLockTime(0);
    return lock_->tryLock();
}

bool WorkflowRunFile::matches() const {
    if (!writable()) return false;
    const QFileInfo info(path_);
    if (info.isSymLink()) return false;
    if (bytes_.isEmpty()) return !info.exists();
    return read(path_) == bytes_;
}

QString WorkflowRunFile::create(const WorkflowRun& run) {
    if (path_.isEmpty() || !ensureSharedDirectory(QFileInfo(path_).absolutePath()) || !lock() || !bytes_.isEmpty()) {
        return tr("Cannot create this workflow run. Check the settings folder.");
    }
    return save(run);
}

QString WorkflowRunFile::open(WorkflowRun& run) {
    lock();
    const auto data = read(path_);
    const auto saved = data ? decodeWorkflowRun(*data) : std::nullopt;
    if (!saved || saved->id != id_ || saved->project != project_) {
        lock_.reset();
        return tr("Cannot read this run. Check the project, file format and version.");
    }
    bytes_ = *data;
    run = *saved;
    return {};
}

QString WorkflowRunFile::save(const WorkflowRun& run) {
    if (!writable()) return tr("This run is read-only. Close it in the other window and reopen it here.");
    const auto data = encodeWorkflowRun(run);
    if (run.id != id_ || run.project != project_ || !decodeWorkflowRun(data)) {
        return tr("This progress record is invalid or too large to save.");
    }
    const auto conflict = tr("The progress file changed. Reopen the run before continuing.");
    if (!matches()) return conflict;
    if (bytes_ == data) return {};
    QSaveFile output(path_);
    if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size()) return output.errorString();
    if (!matches()) return conflict;
    if (!output.commit()) return output.errorString();
    bytes_ = data;
    return {};
}

QString WorkflowRunFile::remove() {
    if (bytes_.isEmpty() || !matches()) return tr("Cannot remove a changed or read-only run.");
    QFile file(path_);
    if (!file.remove()) return file.errorString();
    bytes_.clear();
    lock_.reset();
    return {};
}

}  // namespace je
