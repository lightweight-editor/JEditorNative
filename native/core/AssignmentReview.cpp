#include "core/AssignmentReview.h"

#include "core/HandoffTeam.h"

#include <QCoreApplication>

#include <algorithm>

namespace je {

namespace {

using Kind = HandoffItem::Kind;

QString pathOf(const QString& rule) {
    return rule.startsWith(u'!') ? rule.mid(1) : rule;
}

bool includesPath(const QString& path, const QString& candidate) {
    return candidate == path || (path.endsWith(u'/') && candidate.startsWith(path));
}

QStringList covering(const QStringList& rules, const QString& path) {
    QStringList matched;
    for (const auto& rule : rules) {
        if (includesPath(pathOf(rule), path)) {
            matched << rule;
        }
    }
    return matched;
}

bool protectedPath(const QStringList& matches) {
    return std::any_of(matches.cbegin(), matches.cend(), [](const QString& rule) { return rule.startsWith(u'!'); });
}

QList<AssignmentConflict> intersections(const AssignmentScope& a, const AssignmentScope& b, int left, int right) {
    if (a.rules.isEmpty() || b.rules.isEmpty()) {
        return {{left, right, {}, ScopeOverlap::Unspecified, a.rules, b.rules}};
    }
    QStringList paths;
    for (const auto& rule : a.rules + b.rules) {
        paths << pathOf(rule);
    }
    paths.removeDuplicates();
    paths.sort();
    QList<AssignmentConflict> result;
    for (const auto& path : std::as_const(paths)) {
        const auto first = covering(a.rules, path);
        const auto second = covering(b.rules, path);
        if (first.isEmpty() || second.isEmpty()) {
            continue;
        }
        const bool x = protectedPath(first);
        const bool y = protectedPath(second);
        const bool canLeft = !a.reviewOnly && !x;
        const bool canRight = !b.reviewOnly && !y;
        auto kind = ScopeOverlap::ReviewOnly;
        if (x && y) {
            kind = ScopeOverlap::BothProtected;
        } else if ((x && canRight) || (y && canLeft)) {
            kind = ScopeOverlap::Protected;
        } else if (canLeft && canRight) {
            kind = ScopeOverlap::BothEdit;
        }
        result.append({left, right, path, kind, first, second, canLeft, canRight});
    }
    return result;
}

}  // namespace

QList<AssignmentConflict> reviewAssignments(const QList<AssignmentScope>& scopes) {
    QList<AssignmentConflict> result;
    if (scopes.size() > HandoffTeam::kLimit) {
        return result;
    }
    for (const auto& scope : scopes) {
        if (!std::all_of(scope.rules.cbegin(), scope.rules.cend(), validScopePath)) {
            return {};
        }
    }
    for (int left = 0; left < scopes.size(); ++left) {
        for (int right = left + 1; right < scopes.size(); ++right) {
            result.append(intersections(scopes.at(left), scopes.at(right), left, right));
        }
    }
    return result;
}

QList<AssignmentConflict> reviewAssignments(const HandoffTeam& team) {
    QList<AssignmentScope> scopes;
    for (int i = 0; i < team.parts.size(); ++i) {
        scopes.append({team.scopeRules(i), team.parts.at(i).agentRole() == PartRole::Review});
    }
    return reviewAssignments(scopes);
}

bool AssignmentConflict::allows(ScopeChoice choice) const {
    switch (choice) {
    case ScopeChoice::LeftEdits: return leftWrites;
    case ScopeChoice::RightEdits: return rightWrites;
    case ScopeChoice::LeftFirst:
    case ScopeChoice::RightFirst: return leftWrites && rightWrites;
    }
    return false;
}

int ScopeAgreement::first() const {
    return choice == ScopeChoice::LeftFirst || choice == ScopeChoice::LeftEdits ? issue.left : issue.right;
}

int ScopeAgreement::second() const {
    return first() == issue.left ? issue.right : issue.left;
}

QString ScopeAgreement::text(const HandoffTeam& team) const {
    const auto format = ordered() ? QCoreApplication::translate("HandoffTeam", "%1 · %2 edits first. %3 waits.")
                                  : QCoreApplication::translate("HandoffTeam", "%1 · %2 edits. %3 reviews only.");
    return format.arg(issue.path, team.parts.at(first()).name, team.parts.at(second()).name);
}

QStringList HandoffTeam::scopeRules(int part) const {
    QStringList rules;
    for (int i = 0; i < source.items.size(); ++i) {
        const auto& item = source.items.at(i);
        if (item.kind == Kind::Scope && parts.at(part).rows.contains(i)) {
            rules << item.body;
        }
    }
    return rules;
}

QStringList HandoffTeam::scopeNotes(int part) const {
    QStringList notes;
    for (const auto& agreement : agreements) {
        if (agreement.issue.involves(part)) {
            notes << agreement.text(*this);
        }
    }
    return notes;
}

bool HandoffTeam::scopePending(int part) const {
    const auto& value = parts.at(part);
    if (!value.receipt) {
        return false;
    }
    const auto current = scopeNotes(part);
    return value.communicated != current || (!current.isEmpty() && !value.scopeDelivery);
}

bool HandoffTeam::deliverScope(int part, int assignment, int receipt) {
    if (part < 0 || part >= parts.size() || parts.at(part).receipt != assignment || receipt <= 0 || !scopePending(part)) {
        return false;
    }
    parts[part].communicated = scopeNotes(part);
    parts[part].scopeDelivery = receipt;
    changed();
    return true;
}

bool HandoffTeam::agree(const AssignmentConflict& issue, ScopeChoice choice) {
    if (!issue.allows(choice) || !reviewAssignments(*this).contains(issue)) {
        return false;
    }
    const ScopeAgreement next{issue, choice};
    for (const auto& prior : std::as_const(agreements)) {
        if (prior.issue == issue) {
            if (prior.choice == choice) {
                return true;
            }
            continue;
        }
        if (!includesPath(prior.issue.path, issue.path) && !includesPath(issue.path, prior.issue.path)) {
            continue;
        }
        if ((!prior.ordered() && (prior.second() == next.first() || (next.ordered() && prior.second() == next.second()))) ||
            (!next.ordered() && (next.second() == prior.first() || (prior.ordered() && next.second() == prior.second())))) {
            return false;
        }
    }
    auto copy = *this;
    copy.agreements.removeIf([&](const ScopeAgreement& prior) { return prior.issue == issue; });
    if (next.ordered() && copy.dependsOn(next.first(), next.second())) {
        return false;
    }
    copy.agreements.append(next);
    copy.invalidate(issue.left);
    copy.invalidate(issue.right);
    *this = std::move(copy);
    return true;
}

void HandoffTeam::applyScope(int part, HandoffDraft& result) const {
    for (const auto& agreement : agreements) {
        if (!agreement.issue.involves(part)) {
            continue;
        }
        if (!agreement.ordered() && agreement.second() == part) {
            const auto& path = agreement.issue.path;
            result.items.removeIf([&](const auto& item) {
                return item.kind == Kind::Scope && includesPath(path, item.body);
            });
            if (!result.scope().contains(u'!' + path)) {
                result.items.append({Kind::Scope, QCoreApplication::translate("HandoffTeam", "Review only"), u'!' + path});
            }
        }
        result.items.append({Kind::Coordination, QCoreApplication::translate("HandoffTeam", "Scope agreement"), agreement.text(*this)});
    }
}

namespace {

using Group = CollaborationKind;
using Action = CollaborationAction;

QList<CollaborationIssue> openQuestions(const HandoffTeam& team) {
    QList<CollaborationIssue> result;
    for (int i = 0; i < team.questions.size(); ++i) {
        const auto& question = team.questions.at(i);
        const bool waiting = question.answer.trimmed().isEmpty();
        const auto reason = waiting ? QCoreApplication::translate("HandoffTeam", "Waiting for reply")
                                    : QCoreApplication::translate("HandoffTeam", "Answer not pasted");
        CollaborationIssue issue{Group::Reply, QStringLiteral("question/%1/%2").arg(i).arg(question.revision),
                                 question.question, {}, 0, Action::Question, i};
        for (const int row : question.rows) {
            const auto paths = impactOf(team, row);
            for (auto it = paths.cbegin(); it != paths.cend(); ++it) {
                const auto& part = team.parts.at(it.key());
                if (waiting || (part.role != PartRole::Self && part.receipt && question.waiting(it.key(), part.receipt))) {
                    issue.affected.insert(it.key(), reason);
                }
            }
        }
        if (waiting || !issue.affected.isEmpty()) {
            result.append(issue);
        }
    }
    return result;
}

QList<CollaborationIssue> openScopes(const HandoffTeam& team) {
    const auto conflicts = reviewAssignments(team);
    QList<CollaborationIssue> result;
    QSet<int> unspecified;
    QMap<QString, int> paths;
    for (int i = 0; i < conflicts.size(); ++i) {
        const auto& conflict = conflicts.at(i);
        if (conflict.kind == ScopeOverlap::Unspecified) {
            for (const auto index : {conflict.left, conflict.right}) {
                if (!unspecified.contains(index) && team.scopeRules(index).isEmpty()) {
                    unspecified.insert(index);
                    const auto reason = QCoreApplication::translate("HandoffTeam", "Scope unspecified");
                    result.append({Group::Scope, QStringLiteral("scope/%1").arg(index), team.parts.at(index).name,
                                   {{index, reason}}, 0, Action::Plan, index});
                }
            }
            continue;
        }
        if (conflict.kind == ScopeOverlap::ReviewOnly || conflict.kind == ScopeOverlap::BothProtected ||
            std::any_of(team.agreements.cbegin(), team.agreements.cend(), [&](const auto& entry) { return entry.issue == conflict; })) {
            continue;
        }
        const auto separator = QStringLiteral(" · ");
        if (!paths.contains(conflict.path)) {
            paths.insert(conflict.path, static_cast<int>(result.size()));
            result.append({Group::Scope, QStringLiteral("overlap/%1").arg(i), conflict.path, {}, 0, Action::Scopes, i});
        }
        auto& affected = result[paths.value(conflict.path)].affected;
        affected.insert(conflict.left, conflict.leftRules.join(separator));
        affected.insert(conflict.right, conflict.rightRules.join(separator));
    }
    return result;
}

void collectItems(const HandoffTeam& team, const HandoffHistory& history, const QString& tree, QList<CollaborationIssue>& result) {
    for (int row = 0; row < team.source.items.size(); ++row) {
        const auto& item = team.source.items.at(row);
        const auto owners = team.owners(row);
        const auto title = item.kind == Kind::Criterion || item.kind == Kind::Scope ? item.body : item.title;
        CollaborationIssue link{Group::Match, QStringLiteral("match/%1").arg(row), title, {}, 0, Action::Plan, row};
        CollaborationIssue votes{Group::Reply, QStringLiteral("reviews/%1").arg(row), title, {}, 0, Action::Opinions, row};
        for (const auto index : owners) {
            if (team.missingLink(index, row)) {
                link.affected.insert(index, QCoreApplication::translate("HandoffTeam", "Missing link"));
            }
            if (item.kind == Kind::Criterion && team.parts.at(index).role == PartRole::Review) {
                votes.affected.insert(index, QCoreApplication::translate("HandoffTeam", "Resolve the reviews first."));
            }
        }
        if (owners.isEmpty() || !link.affected.isEmpty()) {
            result.append(link);
        }
        if (votes.affected.size() >= 2 && !team.resolved(row, tree, history)) {
            result.append(votes);
        }
        if (team.checks.value(row).reopen) {
            CollaborationIssue issue{Group::Recheck, QStringLiteral("recheck/%1").arg(row), title, {}, 0, Action::Integration, row};
            for (int index : owners) {
                issue.affected.insert(index, QCoreApplication::translate("HandoffTeam", "Reopened for review"));
            }
            result.append(issue);
        }
    }
}

}  // namespace

QList<CollaborationIssue> pendingAssignments(const HandoffTeam& team, const HandoffHistory& history, const QString& tree) {
    auto result = openQuestions(team);
    result.append(openScopes(team));
    collectItems(team, history, tree, result);
    for (int i = 0; i < team.parts.size(); ++i) {
        const auto& part = team.parts.at(i);
        if (team.scopePending(i)) {
            result.append({Group::Scope, QStringLiteral("update/%1").arg(i), part.name,
                           {{i, QCoreApplication::translate("HandoffTeam", "Scope update needed")}}, 0, Action::Plan, i});
        }
        const bool expired = part.receipt && !history.find(part.receipt);
        if (expired || (!part.confirmed.isEmpty() && part.confirmed != tree)) {
            const auto reason = expired ? QCoreApplication::translate("HandoffTeam", "Source expired")
                                        : QCoreApplication::translate("HandoffTeam", "Version changed");
            result.append({Group::Recheck, QStringLiteral("version/%1").arg(i), part.name, {{i, reason}}, 0, Action::Plan, i});
        }
    }
    return result;
}

}  // namespace je
