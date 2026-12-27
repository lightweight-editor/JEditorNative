#include "core/HandoffTeam.h"

#include <QCoreApplication>

#include <algorithm>

namespace je {

namespace {
using Kind = HandoffItem::Kind;
}

QList<int> HandoffTeam::receiptNumbers() const {
    QList<int> result;
    for (const auto& part : parts) {
        result.append(part.receipt);
    }
    return result;
}

QList<int> HandoffTeam::localTestNumbers() const {
    QList<int> result;
    for (const auto& part : parts) {
        if (part.localTests) {
            result.append(part.localTests);
        }
    }
    return result;
}

bool HandoffTeam::begin(const HandoffDraft& seed) {
    if (!source.empty() || seed.source || seed.purpose != HandoffPurpose::Work || seed.items.isEmpty()) {
        return false;
    }
    if (std::any_of(seed.items.cbegin(), seed.items.cend(), [](const auto& item) {
            return item.kind == Kind::Coordination || item.kind == Kind::DebugStop || item.kind == Kind::Verification;
        })) {
        return false;
    }
    source = seed;
    changed();
    return true;
}

void HandoffTeam::finish() {
    HandoffTeam next;
    next.revision_ = revision_ + 1;
    next.nextIdentity_ = nextIdentity_;
    *this = std::move(next);
}

bool HandoffTeam::add(const QString& name, PartRole role) {
    const auto label = name.trimmed();
    if (label.isEmpty() || parts.size() >= kLimit || std::any_of(parts.cbegin(), parts.cend(), [&](const auto& part) {
            return part.name == label;
        })) {
        return false;
    }
    HandoffPart part;
    part.name = label;
    part.goal = role == PartRole::Review ? QCoreApplication::translate("HandoffTeam", "Review this independently.") : source.goal;
    part.role = role;
    part.identity = nextIdentity_++;
    selected.insert(static_cast<int>(parts.size()));
    parts.append(part);
    changed();
    return true;
}

bool HandoffTeam::addReviewers(int row) {
    if (parts.size() + 2 > kLimit || row < 0 || row >= source.items.size() || source.items.at(row).kind != Kind::Criterion) {
        return false;
    }
    auto copy = *this;
    int number = 1;
    for (int n = 0; n < 2; ++n) {
        while (!copy.add(QCoreApplication::translate("HandoffTeam", "Reviewer %1").arg(number++), PartRole::Review)) {
            if (number > kLimit) {
                return false;
            }
        }
        copy.parts.last().rows.insert(row);
        copy.parts.last().detached.insert(row);
    }
    *this = std::move(copy);
    return true;
}

int HandoffTeam::link(int row) const {
    const auto& criterion = source.items.at(row);
    if (criterion.kind != Kind::Criterion || (!criterion.commentId && criterion.nodeId.isEmpty())) {
        return -1;
    }
    for (int i = 0; i < source.items.size(); ++i) {
        const auto& item = source.items.at(i);
        if ((criterion.commentId && item.kind == Kind::Comment && item.commentId == criterion.commentId) ||
            (!criterion.nodeId.isEmpty() && item.kind == Kind::Failure && item.nodeId == criterion.nodeId)) {
            return i;
        }
    }
    return -2;
}

bool HandoffTeam::assign(int part, int row, bool include) {
    if (part < 0 || part >= parts.size() || row < 0 || row >= source.items.size() || parts.at(part).testKey()) {
        return false;
    }
    auto& value = parts[part];
    if (value.rows.contains(row) == include) {
        return true;
    }
    if (source.items.at(row).kind == Kind::Scope) {
        for (const auto& entry : std::as_const(agreements)) {
            if (entry.issue.involves(part)) {
                invalidate(entry.first() == part ? entry.second() : entry.first());
            }
        }
        agreements.removeIf([part](const auto& entry) { return entry.issue.involves(part); });
    }
    if (include) {
        value.rows.insert(row);
        if (const int linked = link(row); linked >= 0 && !value.detached.contains(row)) {
            value.rows.insert(linked);
        }
    } else {
        value.rows.remove(row);
        value.detached.remove(row);
    }
    ++revisions_[row];
    invalidate(part);
    return true;
}

int HandoffTeam::addScope(int part, const QString& rule) {
    if (part < 0 || part >= parts.size() || parts.at(part).testKey() || !validScopePath(rule)) {
        return -1;
    }
    int count = 0;
    for (int i = 0; i < source.items.size(); ++i) {
        const auto& item = source.items.at(i);
        if (item.kind == Kind::Scope) {
            if (item.body == rule) {
                assign(part, i, true);
                return i;
            }
            ++count;
        }
    }
    if (count >= HandoffDraft::kMaxRules) {
        return -1;
    }
    const auto label = rule.startsWith(u'!') ? QCoreApplication::translate("HandoffTeam", "Do not modify")
                                              : QCoreApplication::translate("HandoffTeam", "In scope");
    const int row = static_cast<int>(source.items.size());
    source.items.append({.kind = Kind::Scope, .title = label, .body = rule, .included = false});
    assign(part, row, true);
    return row;
}

void HandoffTeam::manual(int part, int row) {
    auto& value = parts[part];
    if (!value.testKey() && value.rows.contains(row) && source.items.at(row).kind == Kind::Criterion) {
        value.detached.insert(row);
        invalidate(part);
    }
}

bool HandoffTeam::missingLink(int part, int row) const {
    const auto& value = parts.at(part);
    if (!value.rows.contains(row) || value.detached.contains(row)) {
        return false;
    }
    const int linked = link(row);
    return linked != -1 && !value.rows.contains(linked);
}

QList<int> HandoffTeam::owners(int row) const {
    QList<int> result;
    for (int i = 0; i < parts.size(); ++i) {
        if (parts.at(i).rows.contains(row)) {
            result.append(i);
        }
    }
    return result;
}

QSet<int> HandoffTeam::prerequisites(int part) const {
    auto prior = parts.at(part).prerequisites;
    for (const auto& agreement : agreements) {
        if (agreement.ordered() && agreement.second() == part) {
            prior.insert(agreement.first());
        }
    }
    return prior;
}

bool HandoffTeam::dependsOn(int part, int target) const {
    const auto prior = prerequisites(part);
    return part == target || std::any_of(prior.begin(), prior.end(), [&](int p) { return dependsOn(p, target); });
}

bool HandoffTeam::waitFor(int part, int prior, bool wait) {
    if (part < 0 || prior < 0 || part >= parts.size() || prior >= parts.size() || dependsOn(prior, part)) {
        return false;
    }
    auto& value = parts[part];
    if (wait == value.prerequisites.contains(prior)) {
        return true;
    }
    if (wait) {
        value.prerequisites.insert(prior);
    } else {
        value.prerequisites.remove(prior);
    }
    invalidate(part);
    return true;
}

QStringList HandoffTeam::blockers(int part, const HandoffHistory& history, const QString& tree) const {
    QStringList result;
    for (int i = 0; i < parts.size(); ++i) {
        const auto& prior = parts.at(i);
        const auto* receipt = history.find(prior.receipt);
        if (part != i && dependsOn(part, i) &&
            (tree.isEmpty() || prior.confirmed != tree || scopePending(i) ||
             (prior.role != PartRole::Self && (!receipt || receipt->missingPoint)))) {
            result.append(prior.name);
        }
    }
    return result;
}

HandoffDraft HandoffTeam::draft(int part) const {
    const auto& value = parts.at(part);
    HandoffDraft result;
    result.goal = value.goal;
    for (int i = 0; i < source.items.size(); ++i) {
        if (!value.rows.contains(i)) {
            continue;
        }
        auto item = source.items.at(i);
        item.nodeId = value.target(item.nodeId);
        if (item.kind == Kind::Failure && item.nodeId != source.items.at(i).nodeId) {
            item.title += QStringLiteral(" → ") + item.nodeId;
        }
        if (value.detached.contains(i)) {
            item.commentId = 0;
            item.nodeId.clear();
            if (item.kind == Kind::Comment) {
                item.kind = Kind::Verification;
                item.title = QCoreApplication::translate("HandoffTeam", "Previously handled") + QStringLiteral(" · ") + item.title;
            } else {
                item.title = QCoreApplication::translate("HandoffTeam", "Acceptance criterion");
            }
        }
        item.included = true;
        result.items.append(item);
    }
    if (result.includes(Kind::Failure)) {
        result.session = source.session;
    }
    if (!value.receipt) {
        applyScope(part, result);
    }
    return result;
}

void HandoffTeam::invalidate(int part) {
    for (int i = 0; i < parts.size(); ++i) {
        if (!dependsOn(i, part)) {
            continue;
        }
        auto& value = parts[i];
        value.confirmed.clear();
        value.votes.clear();
        for (int row : std::as_const(value.rows)) {
            ++revisions_[row];
        }
    }
    changed();
}

void HandoffTeam::posted(int part, int receipt) {
    auto& value = parts[part];
    value.receipt = receipt;
    value.communicated = scopeNotes(part);
    value.scopeDelivery = value.communicated.isEmpty() ? 0 : receipt;
    value.criterionIndex.clear();
    int index = 0;
    for (int row = 0; row < source.items.size(); ++row) {
        if (value.rows.contains(row) && source.items.at(row).kind == Kind::Criterion) {
            value.criterionIndex.insert(row, index++);
        }
    }
    invalidate(part);
}

bool HandoffTeam::canAssign(int part, const QString& terminal, const QString& agent, const HandoffHistory& history) const {
    if (part < 0 || part >= parts.size() || terminal.isEmpty()) {
        return false;
    }
    const auto& current = parts.at(part);
    for (int i = 0; i < parts.size(); ++i) {
        const auto& other = parts.at(i);
        if (i == part || !other.receipt || (current.role != PartRole::Review && other.role != PartRole::Review)) {
            continue;
        }
        const bool shared = std::any_of(current.rows.cbegin(), current.rows.cend(), [&](int row) {
            return other.rows.contains(row) && source.items.at(row).kind != Kind::Scope;
        });
        const auto* prior = history.find(other.receipt);
        if (shared && (!prior || prior->terminal == terminal || (!agent.isEmpty() && prior->agentId == agent))) {
            return false;
        }
    }
    return true;
}

Reassignment HandoffTeam::transfer(int part, const QString& name, PartRole role, bool whole, const QSet<int>& criteria) const {
    if (part < 0 || part >= parts.size()) {
        return {};
    }
    const auto& previous = parts.at(part);
    return {revision_, previous.identity, part, previous.testKey(), name.trimmed(), role, whole, criteria};
}

QSet<int> HandoffTeam::transferRows(const Reassignment& change, const QSet<int>& unfinished) const {
    const auto& prior = parts.at(change.part);
    if (change.whole) {
        return prior.rows;
    }
    auto rows = change.criteria;
    if (rows.isEmpty() || parts.size() >= kLimit || !unfinished.contains(rows)) {
        return {};
    }
    for (int row : change.criteria) {
        if (!prior.rows.contains(row) || source.items.at(row).kind != Kind::Criterion || missingLink(change.part, row)) {
            return {};
        }
        if (const int linked = link(row); linked >= 0 && !prior.detached.contains(row)) {
            rows.insert(linked);
        }
    }
    bool remains = false;
    for (int row : prior.rows) {
        if (source.items.at(row).kind == Kind::Scope) {
            rows.insert(row);
        } else if (!rows.contains(row)) {
            remains = true;
        }
    }
    return remains ? rows : QSet<int>{};
}

void HandoffTeam::moveRows(int from, int to, const QSet<int>& rows) {
    auto& previous = parts[from];
    auto& next = parts[to];
    next.rows = rows;
    next.detached = previous.detached & rows;
    next.goal = previous.goal;
    next.prerequisites = previous.prerequisites;
    next.replacements = previous.replacements;
    previous.rows.subtract(rows);
    previous.detached.subtract(rows);
    // 同一意見或案例可能仍是另一項條件的依據。
    // A remaining criterion can still need the same comment or test.
    QSet<int> keep;
    for (int row : std::as_const(previous.rows)) {
        if (const int linked = link(row); linked >= 0 && !previous.detached.contains(row)) {
            keep.insert(linked);
        }
    }
    for (int row : rows) {
        if (source.items.at(row).kind == Kind::Scope || keep.contains(row)) {
            previous.rows.insert(row);
        } else if (checks.value(row).owner == from) {
            checks[row].owner = to;
        }
    }
    for (int i = 0; i < parts.size(); ++i) {
        if (parts.at(i).prerequisites.contains(from)) {
            parts[i].prerequisites.insert(to);
        }
    }
    inheritAgreements(from, to);
    resetAssignment(from);
}

void HandoffTeam::inheritAgreements(int from, int to) {
    // 局部換手不能讓原本只複查的路徑變成可改；新分工編號一定最大。
    // A partial transfer must keep review-only paths protected. The new part always has the highest index.
    const auto before = agreements;
    for (auto agreement : before) {
        auto& issue = agreement.issue;
        if (!issue.involves(from)) {
            continue;
        }
        const bool first = agreement.first() == from;
        if (issue.left == from) {
            issue.left = issue.right;
            issue.leftRules.swap(issue.rightRules);
            std::swap(issue.leftWrites, issue.rightWrites);
        }
        issue.right = to;
        if (agreement.ordered()) {
            agreement.choice = first ? ScopeChoice::RightFirst : ScopeChoice::LeftFirst;
        } else {
            agreement.choice = first ? ScopeChoice::RightEdits : ScopeChoice::LeftEdits;
        }
        agreements.append(agreement);
    }
}

void HandoffTeam::resetAssignment(int part) {
    invalidate(part);
    for (const auto& agreement : std::as_const(agreements)) {
        if (agreement.issue.involves(part)) {
            const int peer = agreement.first() == part ? agreement.second() : agreement.first();
            parts[peer].scopeDelivery = 0;
            invalidate(peer);
        }
    }
    for (int i = 0; i < parts.size(); ++i) {
        if (!dependsOn(i, part)) {
            continue;
        }
        parts[i].scopeDelivery = 0;
        for (auto& question : questions) {
            question.delivery.remove(i);
        }
        for (int row : std::as_const(parts.at(i).rows)) {
            if (source.items.at(row).kind != Kind::Scope) {
                auto& check = checks[row];
                check.reopen = true;
                for (auto& order : check.orders) {
                    order.previous = qMax(order.previous, order.after);
                    order.after = 0;
                    order.control = 0;
                    order.reviewed.clear();
                }
            }
        }
    }
}

int HandoffTeam::reassign(const Reassignment& change, const QSet<int>& unfinished) {
    const int from = change.part;
    if (from < 0 || from >= parts.size() || change.revision != revision_ || change.name.trimmed().isEmpty()) {
        return -1;
    }
    const auto& old = parts.at(from);
    const auto role = old.agentRole();
    if (old.identity != change.identity || old.testKey() != change.source || (!old.receipt && old.role != PartRole::Self) ||
        (change.role != PartRole::Self && change.role != role)) {
        return -1;
    }
    const auto rows = transferRows(change, unfinished);
    if (rows.isEmpty()) {
        return -1;
    }
    const int to = change.whole ? from : static_cast<int>(parts.size());
    const bool review = old.role == PartRole::Review && change.role == PartRole::Self;
    for (int i = 0; i < parts.size(); ++i) {
        if (i != to && parts.at(i).name == change.name.trimmed()) {
            return -1;
        }
    }
    if (review) {
        for (int row : rows) {
            const auto assigned = owners(row);
            if (source.items.at(row).kind == Kind::Criterion && std::count_if(assigned.cbegin(), assigned.cend(), [&](int i) {
                    return parts.at(i).role == PartRole::Review;
                }) >= 2) {
                checks[row].peers = true;
            }
        }
    }
    if (!change.whole) {
        if (!add(change.name, change.role)) {
            return -1;
        }
        moveRows(from, to, rows);
    } else {
        parts[to].identity = nextIdentity_++;
    }
    auto& next = parts[to];
    next.name = change.name.trimmed();
    next.formerRole = role;
    next.role = change.role;
    next.localTests = 0;
    next.receipt = 0;
    next.communicated.clear();
    next.scopeDelivery = 0;
    next.criterionIndex.clear();
    resetAssignment(to);
    return to;
}

QMap<int, QStringList> HandoffTeam::restartEvidence(int from, int to, HandoffHistory& history, int lastSession) {
    QMap<int, QStringList> reruns;
    for (int index = 0; index < parts.size(); ++index) {
        if (!dependsOn(index, from) && !dependsOn(index, to)) continue;
        auto& part = parts[index];
        for (int row : std::as_const(part.rows)) {
            if (source.items.at(row).kind == Kind::Scope) continue;
            auto& check = checks[row];
            check.reassignedAfter = qMax(check.reassignedAfter, lastSession);
            for (auto& order : check.orders) order.previous = qMax(order.previous, lastSession);
        }
        if (index == to) continue;
        const auto work = draft(index);
        const auto ids = work.testIds();
        if (part.testKey()) reruns.insert(part.testKey(), ids);
        if (ids.isEmpty()) part.localTests = 0;
        if (auto* receipt = history.entry(part.receipt)) {
            receipt->recheck = true;
            if (index != from) continue;
            ReceiptWork kept{{}, work.commentIds(), !ids.isEmpty()};
            for (int row : std::as_const(part.rows)) {
                if (part.criterionIndex.contains(row)) kept.criteria.insert(part.criterionIndex.value(row));
            }
            receipt->remaining = std::move(kept);
        }
    }
    return reruns;
}

void HandoffTeam::vote(int part, int row, Opinion opinion, const QString& tree, const QString& note, const QString& evidence) {
    auto& peer = parts[part];
    if (peer.role == PartRole::Review && peer.rows.contains(row) && peer.receipt && !tree.isEmpty()) {
        peer.votes[row] = {opinion, tree, note, evidence, peer.receipt};
        ++revisions_[row];
        changed();
    }
}

ReviewState HandoffTeam::consensus(int row, const QString& tree, const HandoffHistory& history) const {
    int voters = 0;
    QSet<Opinion> opinions;
    QSet<int> receiptIds;
    QSet<QString> terminals;
    QSet<QString> agents;
    for (const int i : owners(row)) {
        const auto& part = parts.at(i);
        if (part.role != PartRole::Review) {
            continue;
        }
        const auto opinion = part.votes.value(row);
        const auto* receipt = history.find(part.receipt);
        if (part.receipt && (!receipt || receipt->missingPoint)) {
            return ReviewState::Missing;
        }
        if (receipt) {
            if (receiptIds.contains(receipt->number) || (!receipt->terminal.isEmpty() && terminals.contains(receipt->terminal)) ||
                (!receipt->agentId.isEmpty() && agents.contains(receipt->agentId))) {
                return ReviewState::Missing;
            }
            terminals.insert(receipt->terminal);
            agents.insert(receipt->agentId);
            receiptIds.insert(receipt->number);
        }
        if (opinion.opinion != Opinion::Waiting && (opinion.tree != tree || opinion.receipt != part.receipt)) {
            return ReviewState::DifferentVersions;
        }
        opinions.insert(opinion.opinion);
        ++voters;
    }
    if (voters < 2 || opinions.contains(Opinion::Waiting)) {
        return ReviewState::Waiting;
    }
    return opinions.size() == 1 ? ReviewState::Same : ReviewState::Disagree;
}

bool HandoffTeam::resolve(int row, Resolution choice, const QString& tree, const QString& reason, const HandoffHistory& history) {
    const auto state = consensus(row, tree, history);
    if (tree.isEmpty() || reason.trimmed().isEmpty() || (state != ReviewState::Same && state != ReviewState::Disagree)) {
        return false;
    }
    auto& log = decisions[row];
    changed();
    log.append({choice, tree, reason.trimmed(), QDateTime::currentDateTime(), revisions_.value(row)});
    constexpr int kMaxDecisions = 20;
    if (log.size() > kMaxDecisions) {
        log.removeFirst();
    }
    return true;
}

bool HandoffTeam::resolved(int row, const QString& tree, const HandoffHistory& history) const {
    const auto log = decisions.constFind(row);
    if (log == decisions.cend() || log->isEmpty()) {
        return false;
    }
    const auto& lastDecision = log->last();
    const auto state = consensus(row, tree, history);
    return lastDecision.choice == Resolution::Adopt && lastDecision.tree == tree && lastDecision.revision == revisions_.value(row)
           && (state == ReviewState::Same || state == ReviewState::Disagree);
}

}  // namespace je
