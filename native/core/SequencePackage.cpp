#include "core/SequencePackage.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace je {
namespace {

QString tr(const char* message) {
    return QCoreApplication::translate("SequencePackage", message);
}

SequenceRead invalid(const QString& field) {
    return {{}, tr("Invalid sequence field · %1").arg(field)};
}

bool alias(const QString& text) {
    if (text.size() < 2 || text.size() > 4 || !text.startsWith(u'T')) return false;
    const int number = text.sliced(1).toInt();
    return number > 0 && number <= SequencePackage::kMaxOrders * SequencePlan::kLimit
           && text == u'T' + QString::number(number);
}

QString finding(const SequenceTrial& trial, const SequenceTrial* baseline) {
    switch (trial.status()) {
        case TrialStatus::Passed:
            return tr("Did not reproduce");
        case TrialStatus::FailedTarget:
            if (!baseline || !trial.comparable(*baseline) || baseline->status() != TrialStatus::FailedTarget
                || trial.evidence.value(trial.plan.target).failureFile.isEmpty()
                || baseline->evidence.value(baseline->plan.target).failureFile.isEmpty())
                return tr("Target failed · no comparable failure");
            if (trial.sameFailure(*baseline)) return tr("Same failure as local baseline");
            return tr("Different failure");
        case TrialStatus::FailedOther:
        case TrialStatus::FailedBefore:
            return tr("Different failure");
        default:
            return tr("Insufficient evidence");
    }
}

}  // namespace

bool shareableNode(const QString& node) {
    return validTestNode(node) && handoffFormat::safeText(node) && handoffFormat::safePath(node.section("::", 0, 0));
}

SourceRef reference(const SequencePackage& package) {
    return {package.id, QCryptographicHash::hash(encodeSequence(package), QCryptographicHash::Sha256)};
}

QByteArray encodeSequence(const SequencePackage& package) {
    QJsonArray orders;
    for (const auto& order : package.orders) {
        orders.append(QJsonObject{{"steps", QJsonArray::fromStringList(order.nodes)}, {"target", order.target + 1}});
    }
    QJsonObject obj{{"format", "jeditor-sequence/1"}, {"id", package.id}, {"source", package.source.id},
                    {"digest", QString::fromLatin1(package.source.digest.toHex())}, {"criterion", package.criterion}, {"orders", orders}};
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

SequenceRead decodeSequence(const QByteArray& data) {
    using namespace handoffFormat;
    if (data.size() > SequencePackage::kMaxBytes) return invalid("64 KiB");
    if (!data.isValidUtf8()) return invalid("UTF-8");
    const auto obj = QJsonDocument::fromJson(data).object();
    SequencePackage result{obj.value("id").toString(),
                           {obj.value("source").toString(), QByteArray::fromHex(obj.value("digest").toString().toLatin1())},
                           obj.value("criterion").toString()};
    if (!validId(result.id) || !validId(result.source.id) || !validId(result.criterion) || result.source.digest.size() != 32)
        return invalid("id/source/digest/criterion");
    const auto orders = obj.value("orders").toArray();
    if (orders.isEmpty() || orders.size() > SequencePackage::kMaxOrders) return invalid("orders");
    for (const auto& value : orders) {
        const auto order = value.toObject();
        const auto steps = order.value("steps").toArray();
        const int target = order.value("target").toInt();
        if (steps.isEmpty() || steps.size() > SequencePlan::kLimit || target < 1 || target > steps.size())
            return invalid("steps/target");
        SequencePlan plan;
        plan.target = target - 1;
        for (const auto& raw : steps) {
            const QString name = raw.toString();
            if (!alias(name) && !shareableNode(name)) return invalid("steps");
            plan.nodes.append(name);
        }
        result.orders.append(plan);
    }
    const auto canonical = encodeSequence(result);
    if (fields(data) != fields(canonical) || obj != QJsonDocument::fromJson(canonical).object()) return invalid("JSON");
    return {result};
}

SequenceFiles loadSequenceFiles(const QStringList& paths, const QString& project) {
    constexpr int kPair = SequenceFiles::kMaxFiles;
    if (paths.isEmpty() || paths.size() > kPair) {
        return {{}, tr("Select a sequence, optionally with its original handoff.")};
    }
    SequenceFiles files;
    files.attachmentPath = paths.first();
    files.bytes = readCopy(files.attachmentPath);
    auto order = decodeSequence(files.bytes);
    if (paths.size() == kPair) files.sourcePath = paths.last();
    if (!order.package && !files.sourcePath.isEmpty()) {
        // 只檢查使用者選取的兩個檔案，檔名和選取順序都不能決定它們的用途。
        // Use only the two selected files. Neither names nor selection order identify their roles.
        files.attachmentPath.swap(files.sourcePath);
        files.bytes = readCopy(files.attachmentPath);
        order = decodeSequence(files.bytes);
    }
    if (!order.package) return {{}, order.error};
    if (paths.size() == kPair) {
        const auto source = loadPackage(files.sourcePath, project);
        if (!source.package) return {{}, source.error};
        const auto reason = sequenceMismatch(*source.package, *order.package);
        if (!reason.isEmpty()) return {{}, reason};
        files.handoff = source.package;
    }
    files.package = order.package;
    return files;
}

QString sequenceMismatch(const HandoffPackage& source, const SequencePackage& package) {
    if (package.source.id != source.id) return tr("Open the original handoff · %1").arg(package.source.id);
    if (package.source != reference(source)) return tr("The handoff content changed · %1").arg(source.id);
    for (const auto& item : source.items) {
        if (item.id == package.criterion && item.kind == PackageItem::Criterion) return {};
    }
    return tr("Missing acceptance criterion · %1").arg(package.criterion);
}

QList<SequencePlan> maskSequences(QList<SequencePlan> orders, const QSet<QString>& disclosed) {
    QMap<QString, QString> aliases;
    for (auto& plan : orders) {
        for (auto& node : plan.nodes) {
            if (!aliases.contains(node)) aliases.insert(node, u'T' + QString::number(aliases.size() + 1));
            if (!disclosed.contains(node) || !shareableNode(node)) node = aliases.value(node);
        }
        plan.required.clear();
    }
    return orders;
}

std::optional<SequencePlan> mapSequence(SequencePlan order, const QMap<QString, QString>& replacements,
                                        const QSet<QString>& reported) {
    QMap<QString, QString> origins;
    for (auto& node : order.nodes) {
        const auto mapped = replacements.value(node, node);
        if (!reported.contains(mapped) || origins.value(mapped, node) != node) return {};
        origins.insert(mapped, node);
        node = mapped;
    }
    if (!order.valid()) return {};
    return order;
}

bool SequenceLink::variant(const SequencePlan& plan) const {
    return present() && (!requested.sameRequest(mapped) || !local.sameRequest(plan));
}

QString SequenceLink::label() const {
    if (!present()) return {};
    return QStringLiteral("jeditor-sequence/1 %1/%2 · %3#%4 · %5")
        .arg(source.id, criterion, attachment.id, QString::number(index + 1), QString::fromLatin1(attachment.digest.toHex()));
}

QString sequenceObservation(const SequenceLink& link, const SequenceTrial& trial, const SequenceTrial* baseline) {
    if (!link.present() || !trial.plan.valid() || link.local.nodes.value(link.local.target) != trial.plan.nodes.at(trial.plan.target)) return {};
    QStringList parts{link.label(), finding(trial, baseline), trialStatusText(trial.status())};
    if (link.variant(trial.plan)) parts.append(tr("Local variant"));
    if (!trial.tree.isEmpty()) parts.append(trial.tree);
    int first = trial.sequence.firstMismatch();
    QStringList outcomes;
    for (int i = 0; i < trial.sequence.steps.size() && i < SequencePlan::kLimit; ++i) {
        const auto& step = trial.sequence.steps.at(i);
        if (!step.passed() && (first < 0 || first > i)) first = i;
        if (step.passed()) outcomes << "+";
        else if (step.failureStage() != CaseStage::None) outcomes << stageName(step.failureStage());
        else outcomes << "?";
    }
    if (first >= 0) parts.append(tr("First deviation · step %1").arg(first + 1));
    parts.append(tr("Target step %1").arg(trial.plan.target + 1));
    parts.append(outcomes.join(u' '));
    return parts.join(QStringLiteral(" · "));
}

}  // namespace je
