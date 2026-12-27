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
            showTeam(tree, true);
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
    return result;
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
