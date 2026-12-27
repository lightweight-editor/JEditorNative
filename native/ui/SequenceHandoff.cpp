#include "ui/AgentHandoffDialog.h"

#include "ui/SequenceRuns.h"
#include "ui/TestsPanel.h"

#include <QComboBox>
#include <algorithm>

namespace je {

void AgentHandoffDialog::addSequence(int session, const QString& text, bool split) {
    if (text.isEmpty() || draft_.purpose != HandoffPurpose::Work || (split && !team_.source.empty())) {
        notice_ = tr("Finish the current handoff or add the trial without splitting.");
        edit();
        return;
    }
    if (!acceptAddition(text)) return;
    const auto sample = tests_->sequences()->sample(session);
    if (!tests_->sequences()->current(session, sample.trial.tree)) {
        notice_ = tr("Local rerun required");
        edit();
        return;
    }
    HandoffItem item{HandoffItem::Kind::Criterion, tr("Execution order") + QStringLiteral(" · #%1").arg(session), text};
    item.sequenceSession = session;
    item.external = true;
    draft_.items.append(item);
    edit();
    recipient_->setCurrentIndex(-1);
    if (split) {
        sampleTeam([this](const QString& tree, bool) {
            if (tree.isEmpty() || !sequencesReady(tree)) {
                notice_ = tr("Version changed. Prepare the part again.");
                updatePreview();
                return;
            }
            showTeam(tree, 0, -1, -1, true);
        });
    }
}

void AgentHandoffDialog::seedSequenceParts(HandoffTeam& plan) const {
    const auto add = [&](const QString& label, PartRole role, const QString& task) {
        if (!plan.add(label, role)) return;
        const int part = static_cast<int>(plan.parts.size()) - 1;
        plan.parts[part].goal = task;
        for (int i = 0; i < plan.source.items.size(); ++i) {
            const auto& item = plan.source.items.at(i);
            if (item.sequenceSession && item.included) plan.assign(part, i, true);
        }
        const int row = static_cast<int>(plan.source.items.size());
        plan.source.items.append({HandoffItem::Kind::Criterion, tr("Acceptance criterion"), task});
        plan.assign(part, row, true);
    };
    add(tr("Investigate"), PartRole::Fix, tr("Identify and fix state left behind by earlier steps."));
    add(tr("Test isolation"), PartRole::Test, tr("Add a regression test and verify the target alone and after its prerequisites."));
}

QStringList AgentHandoffDialog::sequenceReferences(int session) const {
    QStringList result;
    const auto append = [&](const HandoffDraft& draft, const QString& title) {
        for (const auto& item : draft.items) {
            if (item.sequenceSession && (!session || session == item.sequenceSession)) {
                result << title + QStringLiteral(" · ") + item.title;
            }
        }
    };
    append(draft_, tr("Handoff Draft"));
    append(team_.source, tr("Work plan…"));
    for (auto it = team_.checks.cbegin(); it != team_.checks.cend(); ++it) {
        for (const auto& rule : it->orders) {
            if (!session || session == rule.before || session == rule.after || session == rule.control)
                result << tr("Order requirements…") + QStringLiteral(" · #%1").arg(it.key() + 1);
        }
    }
    result.removeDuplicates();
    return result;
}

void AgentHandoffDialog::appendSequenceIssues(QList<CollaborationIssue>& rows) const {
    auto* runs = tests_->sequences();
    for (int i = 0; i < team_.source.items.size(); ++i) {
        const auto& item = team_.source.items.at(i);
        QStringList gaps;
        bool missing = item.sequenceSession && !runs->sample(item.sequenceSession).trial.session;
        if (missing) gaps << tr("Trial expired or changed. Uncheck it or prepare a new observation.");
        for (const auto& rule : team_.checks.value(i).orders) {
            if (!rule.required) continue;
            const auto review = runs->review(rule, teamTree_);
            if (review.gaps.isEmpty()) continue;
            gaps.append(review.gaps);
            missing |= !runs->sample(rule.before).trial.session;
        }
        if (gaps.isEmpty()) continue;
        gaps.removeDuplicates();
        QMap<int, QString> affected;
        for (const auto owner : team_.owners(i)) affected.insert(owner, gaps.join(u'\n'));
        const auto kind = missing ? CollaborationKind::Match : CollaborationKind::Recheck;
        rows.append({kind, QStringLiteral("seq/%1").arg(i), tr("Execution order") + QStringLiteral(" · #%1").arg(i + 1),
                     affected, 0, CollaborationAction::Integration, i});
    }
}

void AgentHandoffDialog::openSequenceIssue(const QString& key) {
    bool ok = false;
    const int row = key.section(u'/', 1).toInt(&ok);
    if (!ok || row < 0 || row >= team_.source.items.size()) return;
    if (!isVisible()) edit();
    const auto revision = team_.revision();
    sampleTeam([this, row, revision](const QString& tree, bool current) {
        if (team_.revision() == revision) showTeamCheck(tree, current, row);
    });
}

bool AgentHandoffDialog::sequencesReady(const QString& tree) const {
    for (const auto& item : draft_.items) {
        if (!item.included || !item.sequenceSession) continue;
        const auto trial = tests_->sequences()->sample(item.sequenceSession).trial;
        if ((!tree.isEmpty() && trial.tree != tree) || !tests_->sequences()->current(item.sequenceSession, trial.tree)) return false;
    }
    return true;
}

void AgentHandoffDialog::confirm(std::optional<Checkpoint> point) {
    if (std::none_of(draft_.items.cbegin(), draft_.items.cend(), [](const auto& item) {
            return item.included && item.sequenceSession;
        })) {
        offerDraft(point);
        return;
    }
    sampleTeam([this, point](const QString& tree, bool) {
        if (tree.isEmpty() || !sequencesReady(tree)) {
            notice_ = tr("Trial expired or changed. Uncheck it or prepare a new observation.");
            updatePreview();
            return;
        }
        setBusy(true);
        offerDraft(point);
    });
}

}  // namespace je
