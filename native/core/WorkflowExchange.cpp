#include "core/WorkflowExchange.h"

#include "core/WorkflowSensitive.h"
#include "core/LspTypes.h"

#include <QCoreApplication>
#include <QFileInfo>

namespace je {

namespace {

QString tr(const char* message) {
    return QCoreApplication::translate("WorkflowExchange", message);
}

}  // namespace

const WorkflowAttempt* workflowExport(const WorkflowRun& run, const QString& step) {
    for (auto it = run.attempts.crbegin(); it != run.attempts.crend(); ++it) {
        if (it->step != step || it->result.outcome == WorkflowOutcome::Declined) continue;
        if (it->action == WorkflowAction::Deliver) return nullptr;
        if (it->action == WorkflowAction::Export)
            return it->result.outcome == WorkflowOutcome::Shared ? &*it : nullptr;
    }
    return nullptr;
}

WorkflowSent writeWorkflowPacket(const WorkflowPacket& packet, const QString& path, const QString& attachment) {
    if (!packet.error.isEmpty()) return {{}, packet.error};
    const auto bytes = encodePackage(packet.package);
    const auto read = decodePackage(bytes);
    if (!read.package) return {{}, read.error};
    for (const auto& item : packet.package.items) {
        if (workflowSensitive(item.text) || workflowSensitive(item.path) || workflowSensitive(item.node))
            return {{}, tr("Remove possible credentials before sharing.")};
    }
    QByteArray order;
    if (packet.sequence) {
        if (attachment.isEmpty() || pathKey(path) == pathKey(attachment) || QFileInfo::exists(attachment))
            return {{}, tr("Choose a separate new file for the test order.")};
        order = encodeSequence(*packet.sequence);
        const auto decoded = decodeSequence(order);
        if (!decoded.package) return {{}, decoded.error};
        const auto problem = sequenceMismatch(packet.package, *decoded.package);
        if (!problem.isEmpty()) return {{}, problem};
    }
    const auto error = saveNewCopy(path, bytes);
    if (!error.isEmpty()) return {{}, error};
    WorkflowSent saved{reference(packet.package), {}};
    if (!order.isEmpty()) {
        const auto issue = saveNewCopy(attachment, order);
        if (!issue.isEmpty()) saved.error = tr("The handoff was saved, but the test order was not. %1").arg(issue);
    }
    return saved;
}

QString WorkflowExchange::add(const SourceRef& expected, const QString& original, const QString& response, const QString& project) {
    const auto loaded = loadPackage(original, project);
    if (!loaded.package) return loaded.error;
    if (expected != reference(*loaded.package) || (!source.id.isEmpty() && source != expected))
        return tr("Choose the handoff from this step and attempt.");
    const auto read = loadReply(response, project);
    if (!read.sheet) return read.error;
    const auto mismatch = replyMismatch(*loaded.package, *read.sheet);
    if (!mismatch.isEmpty()) return mismatch;
    const auto digest = QString::fromLatin1(reference(*read.sheet).digest.toHex());
    if (files.contains(response) && files.value(response) != digest)
        return tr("A matched file changed. Clear its links before reading a replacement.");
    if (!replies.contains(*read.sheet)) {
        if (replies.size() >= ReplySheet::kLimit) return tr("Compare up to %1 replies per handoff.").arg(ReplySheet::kLimit);
        const auto issue = revisionError(replies + QList<ReplySheet>{*read.sheet});
        if (!issue.isEmpty()) return issue;
        replies.append(*read.sheet);
        decisions.clear();
    }
    packagePath = original;
    package = *loaded.package;
    source = expected;
    const auto prior = files.key(digest);
    if (!prior.isEmpty()) files.remove(prior);
    files.insert(response, digest);
    return {};
}

QString WorkflowExchange::verify(const QString& project) const {
    if (replies.isEmpty()) return {};
    const auto original = loadPackage(packagePath, project);
    if (!original.package || reference(*original.package) != source) return tr("The original handoff changed or is unavailable.");
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        const auto reply = loadReply(it.key(), project);
        if (!reply.sheet || QString::fromLatin1(reference(*reply.sheet).digest.toHex()) != it.value())
            return tr("A reply file changed or is missing. Match it again or review the handoff locally.");
    }
    return {};
}

QStringList WorkflowExchange::disputed() const {
    QStringList result;
    for (const auto& row : compareReplies(package, replies)) {
        bool uncertain = row.conflict || row.versions;
        for (const auto& answer : row.answers) {
            if (answer.superseded) continue;
            uncertain |= answer.collision || answer.missing || answer.item.state == ReplyState::Clarify ||
                         answer.item.state == ReplyState::Blocked || answer.item.state == ReplyState::Unanswered;
        }
        if (uncertain) result << row.original.id;
    }
    return result;
}

QStringList WorkflowExchange::gaps() const {
    QStringList result;
    for (const auto& id : disputed()) {
        if (decisions.value(id).trimmed().isEmpty()) result << tr("Resolve the replies about %1.").arg(id);
    }
    return result;
}

void WorkflowExchange::forget() {
    replies.clear();
    files.clear();
    decisions.clear();
    packagePath.clear();
}

}  // namespace je
