#include "core/HandoffTeam.h"

#include <QCoreApplication>

#include <algorithm>

namespace je {

namespace {
using Kind = HandoffItem::Kind;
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
    return true;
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
    selected.insert(static_cast<int>(parts.size()));
    parts.append(part);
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
    if (part < 0 || part >= parts.size() || row < 0 || row >= source.items.size() || parts.at(part).receipt) {
        return false;
    }
    auto& value = parts[part];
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
    value.confirmed.clear();
    return true;
}

void HandoffTeam::manual(int part, int row) {
    auto& value = parts[part];
    if (!value.receipt && value.rows.contains(row) && source.items.at(row).kind == Kind::Criterion) {
        value.detached.insert(row);
        value.confirmed.clear();
        ++revisions_[row];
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

bool HandoffTeam::dependsOn(int part, int target) const {
    const auto& prior = parts.at(part).prerequisites;
    return part == target || std::any_of(prior.begin(), prior.end(), [&](int p) { return dependsOn(p, target); });
}

bool HandoffTeam::waitFor(int part, int prior, bool wait) {
    if (part < 0 || prior < 0 || part >= parts.size() || prior >= parts.size() || dependsOn(prior, part)) {
        return false;
    }
    auto& value = parts[part];
    if (wait) {
        value.prerequisites.insert(prior);
    } else {
        value.prerequisites.remove(prior);
    }
    value.confirmed.clear();
    return true;
}

QStringList HandoffTeam::blockers(int part, const HandoffHistory& history, const QString& tree) const {
    QStringList result;
    for (int i = 0; i < parts.size(); ++i) {
        const auto& prior = parts.at(i);
        if (part != i && dependsOn(part, i) &&
            (tree.isEmpty() || prior.confirmed != tree || (prior.role != PartRole::Self && !history.find(prior.receipt)))) {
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
        if (value.detached.contains(i)) {
            item.commentId = 0;
            item.nodeId.clear();
            item.title = QCoreApplication::translate("HandoffTeam", "Acceptance criterion");
        }
        item.included = true;
        result.items.append(item);
    }
    if (result.includes(Kind::Failure)) {
        result.session = source.session;
    }
    return result;
}

void HandoffTeam::posted(int part, int receipt) {
    auto& value = parts[part];
    value.receipt = receipt;
    value.confirmed.clear();
    value.votes.clear();
    for (int row : std::as_const(value.rows)) {
        ++revisions_[row];
    }
}

void HandoffTeam::vote(int part, int row, Opinion opinion, const QString& tree, const QString& note, const QString& evidence) {
    auto& peer = parts[part];
    if (peer.role == PartRole::Review && peer.rows.contains(row) && peer.receipt && !tree.isEmpty()) {
        peer.votes[row] = {opinion, tree, note, evidence, peer.receipt};
        ++revisions_[row];
    }
}

ReviewState HandoffTeam::consensus(int row, const QString& tree, const HandoffHistory& history) const {
    int voters = 0;
    QSet<Opinion> opinions;
    for (const int i : owners(row)) {
        const auto& part = parts.at(i);
        if (part.role != PartRole::Review) {
            continue;
        }
        const auto opinion = part.votes.value(row);
        if (part.receipt && !history.find(part.receipt)) {
            return ReviewState::Missing;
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
