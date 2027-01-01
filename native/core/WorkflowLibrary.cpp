#include "core/WorkflowLibrary.h"

#include "core/SharedDirectory.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>

namespace je {

namespace {

using Hash = QCryptographicHash;

QString tr(const char* text) {
    return QCoreApplication::translate("WorkflowLibrary", text);
}

QString directory(const QString& config) {
    return QDir(config).filePath(QStringLiteral("workflows/templates"));
}

bool valid(const QString& config, const QString& id) {
    static const QRegularExpression pattern(QStringLiteral("\\A[a-z][a-z0-9-]{0,47}\\z"));
    return !config.isEmpty() && pattern.match(id).hasMatch();
}

QString head(const QString& config, const QString& id) {
    return directory(config) + QStringLiteral("/w-") + id + QStringLiteral(".json");
}

QString history(const QString& config, const QString& id) {
    return directory(config) + QStringLiteral("/w-") + id;
}

QString snapshot(const QString& config, const QString& id, const QByteArray& digest) {
    return history(config, id) + '/' + QString::fromLatin1(digest.toHex()) + QStringLiteral(".json");
}

QByteArray encode(const WorkflowTemplate& entry) {
    const QJsonObject object{{"version", 1}, {"id", entry.id}, {"name", entry.name},
                             {"digest", QString::fromLatin1(entry.digest.toHex())},
                             {"base", QString::fromLatin1(entry.base.toHex())}, {"archived", entry.archived}};
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

bool digestSize(const QByteArray& value) {
    return value.size() == Hash::hashLength(Hash::Sha256);
}

QByteArray read(const QString& path) {
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || info.isSymLink() || info.size() > WorkflowLimits::kBytes || !file.open(QIODevice::ReadOnly))
        return {};
    const auto data = file.read(WorkflowLimits::kBytes + 1);
    if (file.error() != QFileDevice::NoError || data.size() > WorkflowLimits::kBytes) return {};
    return data;
}

QString write(const QString& path, const QByteArray& data, const QByteArray& expected = {}) {
    auto unchanged = [&] {
        QFileInfo info(path);
        return !info.isSymLink() &&
               (expected.isEmpty() ? !info.exists() : Hash::hash(read(path), Hash::Sha256) == expected);
    };
    const auto conflict = tr("The file changed or already exists. Refresh or choose a new name.");
    if (path.isEmpty() || data.isEmpty() || !unchanged()) return conflict;
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size()) return output.errorString();
    if (!unchanged()) return conflict;
    return output.commit() ? QString() : output.errorString();
}

QString store(const QString& config, const WorkflowDefinition& plan, const QByteArray& digest) {
    const auto folder = history(config, plan.id);
    if (!digestSize(digest) || workflowDigest(plan) != digest || QFileInfo(folder).isSymLink() || !ensureSharedDirectory(folder))
        return tr("Check the template version and settings folder.");
    const auto path = snapshot(config, plan.id, digest);
    const auto bytes = encodeWorkflow(plan);
    if (read(path) == bytes) return {};
    return write(path, bytes);
}

bool acquire(QLockFile& lock) {
    lock.setStaleLockTime(0);
    return lock.tryLock();
}

QString locked() {
    return tr("Another window is saving this template. Refresh before continuing.");
}

QByteArray encodeNotes(const WorkflowImportNotes& notes) {
    QJsonArray all;
    for (const auto& source : notes.sources) {
        if (!digestSize(source.digest)) return {};
        QJsonArray lines;
        for (int line : source.lines) lines.append(line);
        all.append(QJsonObject{{"source", QString::fromLatin1(source.digest.toHex())}, {"lines", lines},
                               {"excluded", source.excluded}, {"rewritten", source.rewritten}, {"step", source.reportStep},
                               {"cases", source.reported}, {"failed", source.failed}, {"skipped", source.skipped}});
    }
    return QJsonDocument(all).toJson(QJsonDocument::Compact);
}

QString saveNotes(const QString& path, const WorkflowImportNotes& notes) {
    if (notes.sources.isEmpty()) return {};
    const auto data = encodeNotes(notes);
    if (data.isEmpty() || data.size() > WorkflowLimits::kBytes || notes.sources.size() > WorkflowLimits::kSources)
        return tr("Check the import references before saving.");
    const auto old = read(path);
    if (data == old) return {};
    return write(path, data, old.isEmpty() ? QByteArray() : Hash::hash(old, Hash::Sha256));
}

}  // namespace

QList<WorkflowTemplate> WorkflowLibrary::list() const {
    QList<WorkflowTemplate> result;
    if (config.isEmpty()) return result;
    const auto files = QDir(directory(config)).entryInfoList({QStringLiteral("w-*.json")},
                                                            QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const auto& file : files) result.append(current(file.completeBaseName().mid(2)));
    return result;
}

WorkflowTemplate WorkflowLibrary::current(const QString& id) const {
    WorkflowTemplate entry{.id = id};
    const auto invalid = tr("Cannot read the template index. Check its ID and format.");
    if (!valid(config, id)) {
        entry.error = invalid;
        return entry;
    }
    const auto path = head(config, id);
    const QFileInfo info(path);
    if (!info.exists() && !info.isSymLink()) return entry;
    const auto bytes = read(path);
    const auto object = QJsonDocument::fromJson(bytes).object();
    entry.digest = QByteArray::fromHex(object.value("digest").toString().toLatin1());
    entry.name = object.value("name").toString();
    entry.base = QByteArray::fromHex(object.value("base").toString().toLatin1());
    entry.archived = object.value("archived").toBool();
    if (encode(entry) != bytes || !digestSize(entry.digest) || (!entry.base.isEmpty() && !digestSize(entry.base))
        || entry.name.isEmpty() || entry.name.size() > WorkflowLimits::kLabel * 2 || workflowSensitive(entry.name)) {
        return {.id = id, .error = invalid};
    }
    entry.revision = Hash::hash(bytes, Hash::Sha256);
    entry.modified = info.lastModified();
    return entry;
}

QList<WorkflowTemplate> WorkflowLibrary::versions(const QString& id) const {
    QList<WorkflowTemplate> result;
    if (!valid(config, id)) return result;
    const auto files = QDir(history(config, id)).entryInfoList({QStringLiteral("*.json")},
                                                               QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const auto& file : files) {
        const auto digest = QByteArray::fromHex(file.completeBaseName().toLatin1());
        if (digestSize(digest) && QString::fromLatin1(digest.toHex()) == file.completeBaseName())
            result.append({.id = id, .digest = digest, .modified = file.lastModified()});
    }
    return result;
}

WorkflowRead WorkflowLibrary::load(const QString& id, const QByteArray& digest) const {
    if (valid(config, id) && digestSize(digest) && !QFileInfo(history(config, id)).isSymLink()) {
        const auto bytes = read(snapshot(config, id, digest));
        if (!bytes.isEmpty() && Hash::hash(bytes, Hash::Sha256) == digest) {
            auto result = decodeWorkflow(bytes);
            if (result.plan && result.plan->id == id && workflowDigest(*result.plan) == digest) return result;
        }
    }
    return {{}, tr("This version is missing or changed. Locate the original definition to restore it.")};
}

WorkflowImportNotes WorkflowLibrary::notes(const QString& id, const QByteArray& digest) const {
    if (!valid(config, id) || !digestSize(digest) || QFileInfo(history(config, id)).isSymLink()) return {};
    const auto bytes = read(snapshot(config, id, digest) + QStringLiteral(".sources"));
    const auto list = QJsonDocument::fromJson(bytes).array();
    if (list.isEmpty() || list.size() > WorkflowLimits::kSources) return {};
    WorkflowImportNotes notes;
    for (const auto& item : list) {
        const auto obj = item.toObject();
        auto& source = notes.sources.emplaceBack();
        source.digest = QByteArray::fromHex(obj.value("source").toString().toLatin1());
        for (const auto& line : obj.value("lines").toArray()) source.lines.append(line.toInt());
        source.excluded = obj.value("excluded").toInt();
        source.rewritten = obj.value("rewritten").toInt();
        source.reportStep = obj.value("step").toInt();
        source.reported = obj.value("cases").toInt();
        source.failed = obj.value("failed").toInt();
        source.skipped = obj.value("skipped").toInt();
    }
    if (encodeNotes(notes) != bytes) return {};
    return notes;
}

QString WorkflowLibrary::save(const WorkflowDefinition& plan, const QByteArray& expected,
                              const std::optional<WorkflowDefinition>& imported, const WorkflowImportNotes& notes) const {
    if (!valid(config, plan.id) || (imported && imported->id != plan.id) || !ensureSharedDirectory(directory(config)))
        return tr("Check the workflow ID and the settings folder.");
    const auto path = head(config, plan.id);
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!acquire(lock)) return locked();
    auto entry = current(plan.id);
    if (!entry.error.isEmpty()) return entry.error;
    if (entry.revision != expected) return tr("The template has changed. Compare versions before saving.");
    entry.name = plan.name;
    entry.digest = workflowDigest(plan);
    entry.archived = false;
    if (imported) {
        entry.base = workflowDigest(*imported);
        const auto error = store(config, *imported, entry.base);
        if (!error.isEmpty()) return error;
    }
    const auto error = store(config, plan, entry.digest);
    if (!error.isEmpty()) return error;
    const auto problem = saveNotes(snapshot(config, plan.id, entry.digest) + QStringLiteral(".sources"), notes);
    if (!problem.isEmpty()) return problem;
    const auto data = encode(entry);
    return Hash::hash(data, Hash::Sha256) == expected ? QString() : write(path, data, expected);
}

QString WorkflowLibrary::archive(const WorkflowTemplate& entry, bool archived) const {
    if (!valid(config, entry.id) || entry.revision.isEmpty()) return tr("Select a saved template.");
    const auto path = head(config, entry.id);
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!acquire(lock)) return locked();
    auto stored = current(entry.id);
    if (stored.revision != entry.revision) return tr("The template has changed. Compare versions before saving.");
    stored.archived = archived;
    return write(path, encode(stored), entry.revision);
}

QString WorkflowLibrary::repair(const WorkflowDefinition& plan, const QByteArray& digest) const {
    if (!valid(config, plan.id) || !ensureSharedDirectory(directory(config))) return tr("Check the workflow ID and the settings folder.");
    QLockFile lock(head(config, plan.id) + QStringLiteral(".lock"));
    return acquire(lock) ? store(config, plan, digest) : locked();
}

QStringList teamWorkflowFiles(const QString& folder) {
    QStringList paths;
    if (folder.isEmpty()) return paths;
    const QStringList patterns{"*.workflow.json", "*.workflow.yml", "*.workflow.yaml"};
    const auto files = QDir(folder).entryInfoList(patterns, QDir::Files | QDir::NoSymLinks, QDir::Name);
    for (const auto& file : files) paths.append(file.absoluteFilePath());
    return paths;
}

WorkflowRead readWorkflowFile(const QString& path, const QString& project) {
    const auto bytes = read(path);
    if (bytes.isEmpty()) return {{}, tr("Choose a non-empty workflow file up to 256 KiB, without links.")};
    return decodeWorkflow(bytes, project);
}

QString exportWorkflow(const QString& path, const WorkflowDefinition& plan) {
    const auto bytes = encodeWorkflow(plan);
    if (bytes.isEmpty()) return tr("Check this workflow before sharing.");
    return write(path, bytes);
}

}  // namespace je
