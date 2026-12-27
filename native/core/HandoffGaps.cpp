#include "core/HandoffGaps.h"

#include "core/WorktreeComparison.h"

#include <QCoreApplication>

namespace je {
namespace {

using Kind = HandoffItem::Kind;

QString tr(const char* text) {
    return QCoreApplication::translate("HandoffGaps", text);
}

void appendTrials(ChangeImpact& impact, const HandoffTeam& team, int row) {
    const auto add = [&](int session) {
        if (session > 0 && !impact.trials.contains(session)) impact.trials.append(session);
    };
    add(team.source.items.at(row).sequenceSession);
    const auto check = team.checks.value(row);
    for (const auto& order : check.orders) {
        add(order.before);
        add(order.after);
        add(order.control);
    }
}

void offer(HandoffDraft& draft, int row, const QString& title, const QString& body, bool external = false, int session = 0) {
    if (body.trimmed().isEmpty()) return;
    const auto label = tr("Item %1 · %2").arg(row + 1).arg(title);
    draft.items.append({Kind::Criterion, label, body, 0, {}, external, false, session});
}

QString ancestorLocation(const ChangeRef& link) {
    if (link.baseStart < 0) return link.path;
    QString lines;
    if (link.baseCount == 0) {
        lines = link.baseStart ? tr("After line %1").arg(link.baseStart) : tr("Before the first line");
    } else {
        lines = link.baseCount == 1 ? tr("Line %1").arg(link.baseStart + 1)
                                    : tr("Lines %1–%2").arg(link.baseStart + 1).arg(link.baseStart + link.baseCount);
    }
    return QStringList{link.path, tr("Common ancestor"), lines}.join(QStringLiteral(" · "));
}

void missingChanges(HandoffDraft& draft, int row, const TeamChecks& rule, const IntegrationReport& report) {
    if (!rule.integration) return;
    for (const auto& link : rule.links) {
        const int index = matchingChange(report, link);
        if (index < 0 || report.items.at(index).satisfied()) continue;
        const auto status = report.items.at(index).status;
        if (status != IntegrationStatus::Missing && status != IntegrationStatus::Different) continue;
        QString title = tr("Missing or different");
        if (!link.source.isEmpty()) {
            if (link.source == report.roots.at(0).path) title += QStringLiteral(" · A");
            if (link.source == report.roots.at(1).path) title += QStringLiteral(" · B");
        }
        offer(draft, row, title, ancestorLocation(link), true);
    }
}

void failedSteps(HandoffDraft& draft, int row, const TeamChecks& rule, const RemainingWork& work) {
    QSet<int> shown;
    for (const auto& order : rule.orders) {
        const int threshold = qMax(rule.reassignedAfter, qMax(order.before, order.previous));
        if (!order.required || order.after <= threshold) continue;
        const auto trial = work.trials.constFind(order.after);
        if (trial == work.trials.cend() || trial->session < order.after || trial->tree != work.tree || shown.contains(trial->session)) continue;
        const auto status = trial->status();
        if (status != TrialStatus::FailedBefore && status != TrialStatus::FailedTarget && status != TrialStatus::FailedOther) continue;
        shown.insert(trial->session);
        for (const auto& step : trial->sequence.steps) {
            const auto stage = step.failureStage();
            if (stage == CaseStage::None || step.started < 0) continue;
            const auto title = tr("Trial #%1 · Step %2 · %3").arg(trial->session).arg(step.started + 1).arg(stageName(stage));
            offer(draft, row, title, step.node, true, trial->session);
        }
    }
}

}  // namespace

ChangeImpact traceChange(const HandoffTeam& team, const ChangeRef& ref) {
    ChangeImpact result;
    QSet<int> affected;
    for (int row = 0; row < team.source.items.size(); ++row) {
        if (!team.checks.value(row).links.contains(ref)) continue;
        result.rows.append(row);
        appendTrials(result, team, row);
        for (int owner : team.owners(row)) {
            if (!result.owners.contains(owner)) result.owners.append(owner);
        }
        const auto paths = impactOf(team, row);
        for (auto it = paths.cbegin(); it != paths.cend(); ++it) {
            for (const auto& path : it.value()) {
                if (path.size() > 1) affected.insert(it.key());
            }
        }
    }
    for (int part = 0; part < team.parts.size(); ++part) {
        if (!affected.contains(part)) continue;
        result.downstream.append(part);
        for (int row = 0; row < team.source.items.size(); ++row) {
            if (team.parts.at(part).rows.contains(row)) appendTrials(result, team, row);
        }
    }
    return result;
}

HandoffDraft gapDraft(const HandoffTeam& team, int owner, const IntegrationReport* report, const RemainingWork& work) {
    if (owner < 0 || owner >= team.parts.size() || !team.selected.contains(owner) || work.tree.isEmpty()) return {};
    const auto& part = team.parts.at(owner);
    if (part.role == PartRole::Self || part.receipt <= 0) return {};
    HandoffDraft draft;
    for (auto it = work.reasons.cbegin(); it != work.reasons.cend(); ++it) {
        const int row = it.key();
        if (row < 0 || row >= team.source.items.size() || !part.rows.contains(row)) continue;
        const auto rule = team.checks.value(row);
        const auto& item = team.source.items.at(row);
        if (rule.owner != owner || item.kind == Kind::DebugStop) continue;
        const auto label = item.kind == Kind::Criterion ? item.body : item.title;
        if (!item.sequenceSession || (item.sequenceSession > rule.reassignedAfter && work.observations.contains(item.sequenceSession))) {
            offer(draft, row, tr("Acceptance criterion"), label, item.external, item.sequenceSession);
        }
        for (const auto& reason : it.value()) offer(draft, row, tr("Missing evidence"), reason, item.external);
        if (report && work.tree == report->tree) missingChanges(draft, row, rule, *report);
        failedSteps(draft, row, rule, work);
        for (const auto& question : team.questions) {
            if (question.rows.contains(row) && question.answer.trimmed().isEmpty()) {
                offer(draft, row, tr("Question"), question.question, true);
            }
        }
    }
    if (draft.items.isEmpty()) return {};
    draft.purpose = HandoffPurpose::Return;
    draft.source = part.receipt;
    if (part.agentRole() == PartRole::Review) {
        draft.goal = tr("Review these remaining issues without editing files.");
    } else if (!team.scopeRules(owner).isEmpty() || !team.scopeNotes(owner).isEmpty()) {
        draft.goal = tr("Check these issues within the agreed scope. Keep review-only files unchanged.");
    } else {
        draft.goal = tr("Please fix these remaining issues.");
    }
    return draft;
}

}  // namespace je
