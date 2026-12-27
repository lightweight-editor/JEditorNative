#include "ui/AgentHandoffDialog.h"

#include "core/ReviewComments.h"
#include "ui/TestsPanel.h"

#include <algorithm>
#include <limits>

namespace je {

namespace {

using Action = CollaborationAction;
using Group = CollaborationKind;
using Dialog = AgentHandoffDialog;

void addChecks(QList<CollaborationIssue>& rows, const HandoffTeam& team, const HandoffHistory& history,
               const TestsPanel& tests, const ReviewCommentStore& comments, const QString& tree) {
    for (int i = 0; i < team.parts.size(); ++i) {
        const auto& part = team.parts.at(i);
        const auto* receipt = history.find(part.receipt);
        const int key = part.testKey();
        if (part.localTests || (receipt && receipt->needsTests())) {
            if (!tests.canReassignHandoff(key, tests.handoffTargets(key))) {
                rows.append({Group::Match, QStringLiteral("tests/%1").arg(key), part.name,
                             {{i, Dialog::tr("No local test cases")}}, 0, Action::Tests, key});
            } else if (!tests.handoffVerified(key, tree)) {
                rows.append({Group::Recheck, QStringLiteral("tests/%1").arg(key), part.name,
                             {{i, Dialog::tr("Run all targets on this version.")}}, 0, Action::Tests, key});
            }
        }
        if (!receipt) continue;
        QStringList reasons;
        if (!receipt->acceptedFor(tree, tests.handoffRevision(key))) {
            reasons << (receipt->point && !receipt->missingPoint ? Dialog::tr("Check acceptance for #%1").arg(key)
                                                                : Dialog::tr("No checkpoint for this handoff"));
        }
        for (int id : receipt->activeComments()) {
            const auto* comment = comments.find(id);
            if (!comment || !comment->handled) reasons << Dialog::tr("Open or missing comment #%1").arg(id);
        }
        if (!reasons.isEmpty()) {
            rows.append({Group::Recheck, QStringLiteral("receipt/%1").arg(key), part.name,
                         {{i, reasons.join(u'\n')}}, 0, Action::Receipt, key});
        }
    }
}

void addIndependent(QList<CollaborationIssue>& rows, const HandoffTeam& team, const HandoffHistory& history, const QString& tree) {
    QSet<int> blocked;
    for (const auto& row : std::as_const(rows)) {
        for (auto it = row.affected.cbegin(); it != row.affected.cend(); ++it) {
            blocked.insert(it.key());
        }
    }
    for (int i = 0; i < team.parts.size(); ++i) {
        const auto& part = team.parts.at(i);
        if (blocked.contains(i) || part.rows.isEmpty() || part.receipt || (!tree.isEmpty() && part.confirmed == tree) ||
            !team.blockers(i, history, tree).isEmpty()) {
            continue;
        }
        rows.append({Group::Ready, QStringLiteral("ready/%1").arg(i), part.name, {{i, Dialog::tr("Ready to start")}},
                     0, Action::Plan, i});
    }
}

QString partVersion(const HandoffPart& part, const HandoffReceipt* receipt, const QString& tree) {
    QStringList labels{part.name};
    if (part.receipt) {
        labels << QStringLiteral("#%1").arg(part.receipt);
        if (receipt) {
            labels << receipt->terminal;
        }
    }
    if (!part.confirmed.isEmpty()) {
        labels << part.confirmed;
    } else if (receipt && receipt->point) {
        labels << receipt->point->tree;
    }
    if (tree.isEmpty()) {
        labels << Dialog::tr("Version changed");
    } else if (!labels.contains(tree)) {
        labels << tree;
    }
    return labels.join(QStringLiteral(" · "));
}

}  // namespace

QList<CollaborationIssue> AgentHandoffDialog::collaborationIssues() const {
    if (project_ != queue_->project()) {
        return {};
    }
    auto rows = pendingAssignments(team_, history_, teamTree_);
    addChecks(rows, team_, history_, *tests_, *comments_, teamTree_);
    appendSequenceIssues(rows);
    addIndependent(rows, team_, history_, teamTree_);
    for (auto& row : rows) {
        int earliest = std::numeric_limits<int>::max();
        QStringList stamp{QString::number(team_.revision()), teamTree_};
        for (auto it = row.affected.begin(); it != row.affected.end(); ++it) {
            const int index = it.key();
            if (index < 0 || index >= team_.parts.size()) {
                continue;
            }
            const auto& part = team_.parts.at(index);
            const auto* receipt = history_.find(part.receipt);
            it.value() = partVersion(part, receipt, teamTree_) + QStringLiteral(" · ") + it.value();
            stamp << QString::number(part.identity) << QString::number(part.testKey())
                  << QString::number(tests_->handoffRevision(part.testKey()));
            if (part.receipt) {
                earliest = std::min(earliest, part.receipt);
            }
        }
        if (!row.order) {
            row.order = earliest;
        }
        row.key = stamp.join(u'.') + u'|' + row.key;
    }
    return rows;
}

void AgentHandoffDialog::openCollaborationIssue(const QString& key) {
    const auto rows = collaborationIssues();
    const auto found = std::find_if(rows.cbegin(), rows.cend(), [&](const auto& row) { return row.key == key; });
    if (found == rows.cend()) {
        emit receiptsChanged();
        return;
    }
    const auto route = key.section(u'|', 1);
    if (route.startsWith(QStringLiteral("seq/"))) {
        openSequenceIssue(route);
        return;
    }
    const auto& row = *found;
    if (row.action == Action::Tests) {
        tests_->selectHandoff(row.item);
        emit testsRequested();
        if (row.kind == Group::Match) tests_->planReruns({row.item});
        return;
    }
    edit();
    switch (row.action) {
    case Action::Plan:
        if (row.kind == Group::Match) {
            openPlan(row.affected.isEmpty() ? 0 : row.affected.firstKey(), -1, row.item);
        } else {
            openPlan(std::max(0, row.item));
        }
        break;
    case Action::Scopes: openPlan(row.affected.firstKey(), row.item); break;
    case Action::Question: editQuestion(row.item, {}, {}); break;
    case Action::Receipt: selectReceipt(row.item); assess(); break;
    case Action::Opinions: showOpinions({}, row.item); break;
    case Action::Integration:
        sampleTeam([this, focus = row.item](const QString& tree, bool current) { showTeamCheck(tree, current, focus); });
        break;
    case Action::Tests: break;
    }
}

}  // namespace je
