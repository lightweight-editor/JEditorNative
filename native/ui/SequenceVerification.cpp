#include "ui/SequenceRuns.h"

#include "ui/TestsPanel.h"

#include <algorithm>
#include <utility>

namespace je {
namespace {

bool sameSetup(const SequenceSample& a, const SequenceSample& b) {
    return a.console && b.console == a.console && a.configuration == b.configuration && a.directory == b.directory
        && a.root == b.root;
}

bool sameMapping(const SequenceSample& a, const SequenceSample& b) {
    if (!a.link.present() && !b.link.present()) return true;
    return a.link.present() && b.link.present() && a.link.attachment == b.link.attachment
        && a.link.index == b.link.index && a.link.requested.sameRequest(b.link.requested)
        && a.link.mapped.sameRequest(b.link.mapped);
}

bool adverse(TrialStatus status) {
    return status == TrialStatus::FailedBefore || status == TrialStatus::FailedOther || status == TrialStatus::FailedTarget
        || status == TrialStatus::Reordered || status == TrialStatus::Skipped;
}

}  // namespace

void SequenceRuns::starting(TestConsole* console) {
    if (!console->subset_) {
        for (auto& entry : history_) {
            if (entry.console != console) continue;
            entry.fullSession = 0;
            entry.fullTree.clear();
        }
    }
    emit changed();
}

void SequenceRuns::recordFull(const SequenceSample& finished) {
    const auto& trial = finished.trial;
    const auto& steps = trial.sequence.steps;
    bool pass = !trial.cancelled && trial.processComplete && !trial.tree.isEmpty() && trial.sequence.reliable()
        && std::all_of(steps.cbegin(), steps.cend(), [](const auto& step) { return step.passed(); });
    if (pass) {
        const auto actual = trial.sequence.actual();
        const QSet<QString> passed(actual.cbegin(), actual.cend());
        for (auto& entry : history_) {
            if (!sameSetup(entry, finished) || !passed.contains(entry.selected)) continue;
            entry.fullSession = trial.session;
            entry.fullTree = trial.tree;
        }
        pass = passed.contains(finished.selected);
    }
    emit fullSettled(trial.session, pass);
}

void SequenceRuns::rememberCounterexamples(SequenceSample& finished) {
    const auto& trial = finished.trial;
    if (trial.tree.isEmpty()) return;
    const bool failed = adverse(trial.status());
    for (auto& entry : history_) {
        if (!sameSetup(entry, finished) || entry.trial.tree != trial.tree || !entry.trial.plan.sameRequest(trial.plan)) continue;
        if (failed) entry.counterexample = trial.session;
        finished.counterexample = qMax(finished.counterexample, entry.counterexample);
        if (adverse(entry.trial.status())) finished.counterexample = qMax(finished.counterexample, entry.trial.session);
    }
}

SequenceTrial SequenceRuns::failureForReturn(const SequenceRule& rule, const QString& tree) const {
    if (!rule.required || busy() || rule.after <= qMax(rule.before, rule.previous) || !current(rule.after, tree)) return {};
    const auto before = sample(rule.before);
    const auto after = sample(rule.after);
    if (!available(before) || !sameSetup(before, after) || !sameMapping(before, after)
        || !before.trial.plan.sameRequest(after.trial.plan)) return {};
    const int last = qMax(after.counterexample, rule.after);
    const auto candidate = sample(last);
    if (!current(last, tree) || !sameSetup(after, candidate) || !sameMapping(after, candidate)
        || !after.trial.plan.sameRequest(candidate.trial.plan)) return {};
    const auto status = candidate.trial.status();
    if (status != TrialStatus::FailedBefore && status != TrialStatus::FailedTarget && status != TrialStatus::FailedOther) return {};
    return candidate.trial;
}

SequenceReview SequenceRuns::review(const SequenceRule& rule, const QString& tree) const {
    const auto before = sample(rule.before);
    const auto after = sample(rule.after);
    const auto control = sample(rule.control);
    SequenceProof proof;
    if (available(before)) proof.before = &before.trial;
    if (available(after)) proof.after = &after.trial;
    if (available(control) && sameSetup(before, control)) proof.control = &control.trial;
    proof.sameConfiguration = sameSetup(before, after);
    proof.sameMapping = sameMapping(before, after);
    proof.counterexample = after.counterexample;
    if (available(before) && before.fullTree == tree) proof.fullRun = before.fullSession;
    auto result = reviewSequence(rule, proof, tree);
    if (!before.trial.origin.isEmpty()) result.details << before.trial.origin;
    if (before.trial.variant) result.details << tr("Local variant");
    if (rule.required && (busy() || (panel_->unsaved_ && panel_->unsaved_()))) {
        result.gaps << tr("Local rerun required");
        result.confirmation.clear();
    }
    return result;
}

}  // namespace je
