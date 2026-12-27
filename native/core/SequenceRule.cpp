#include "core/SequenceRule.h"

#include <QCoreApplication>

namespace je {
namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("SequenceRule", text);
}

QString describe(const QString& label, const SequenceTrial* trial, int expected) {
    if (!expected) return label + QStringLiteral(" · ") + tr("Not selected");
    QString value = label + QStringLiteral(" · #%1 · ").arg(expected);
    if (!trial || trial->session != expected) return value + tr("Source expired");
    return value + trialStatusText(trial->status()) + QStringLiteral(" · ") + trial->tree;
}

bool conditions(const SequenceTrial& before, const SequenceTrial& after, QStringList& changes) {
    if (before.evidence.size() != before.plan.nodes.size() || after.evidence.size() != before.evidence.size()) return false;
    for (int i = 0; i < before.evidence.size(); ++i) {
        const auto& a = before.evidence.at(i).conditions;
        const auto& b = after.evidence.at(i).conditions;
        if (a.pythonVersion.isEmpty() || a.pythonVersion != b.pythonVersion || a.configDigest.isEmpty()
            || a.configDigest != b.configDigest || a.testDigest.isEmpty() || b.testDigest.isEmpty()
            || a.fixtureDigest.isEmpty() || b.fixtureDigest.isEmpty()) return false;
        if (a.testDigest != b.testDigest) changes << tr("Step %1 · test file changed").arg(i + 1);
        if (a.fixtureDigest != b.fixtureDigest) changes << tr("Step %1 · fixtures changed").arg(i + 1);
    }
    return true;
}

void assess(const SequenceRule& rule, const SequenceProof& proof, const QString& tree, SequenceReview& result) {
    const auto* before = proof.before;
    const auto* after = proof.after;
    if (!before || !rule.before || before->session != rule.before || !before->sameFailure(*before))
        result.gaps << tr("Select a verified failure of the target before the fix.");
    if (!after || !rule.after || after->session != rule.after || after->status() != TrialStatus::Passed || tree.isEmpty()
        || after->tree != tree || rule.after <= qMax(rule.before, rule.previous))
        result.gaps << tr("Run the same order on the current saved version.");
    if (!result.gaps.isEmpty()) return;
    if (!proof.sameConfiguration || !proof.sameMapping || !before->plan.sameRequest(after->plan)) {
        result.gaps << tr("The requested order, local mapping or configuration changed.");
        return;
    }
    QStringList changes;
    if (!conditions(*before, *after, changes)) {
        result.gaps << tr("Check the interpreter, configuration and test sources.");
        return;
    }
    if (proof.counterexample) {
        changes << describeCounterexample(proof.counterexample, proof.counterexampleTrial);
        if (proof.counterexample >= rule.after) result.gaps << tr("Rerun after the counterexample.");
    }
    if (proof.fullRun <= rule.previous) result.gaps << tr("Run the full configuration on this version.");
    result.details << changes;
    if (!changes.isEmpty() && proof.counterexample < rule.after) {
        result.confirmation = QStringLiteral("%1/%2/%3/%4").arg(rule.before).arg(rule.after).arg(proof.counterexample).arg(tree);
        if (rule.reviewed != result.confirmation) result.gaps << tr("Review the changed tests or counterexamples.");
        else result.details << tr("Confirmed");
    }
}

}  // namespace

QString describeCounterexample(int session, const SequenceTrial* trial) {
    const auto status = trial && trial->session == session ? trialStatusText(trial->status()) : tr("Source expired");
    return tr("Counterexample on this version · #%1").arg(session) + QStringLiteral(" · ") + status;
}

int SequenceCounterexamples::latest(const QString& tree) const {
    for (const auto& [version, session] : versions_) {
        if (version == tree) return session;
    }
    return 0;
}

void SequenceCounterexamples::record(const QString& tree, int session) {
    if (tree.isEmpty() || session <= latest(tree)) return;
    versions_.removeIf([&tree](const auto& entry) { return entry.first == tree; });
    versions_.prepend({tree, session});
    if (versions_.size() > kSequenceHistoryLimit) versions_.removeLast();
}

SequenceReview reviewSequence(const SequenceRule& rule, const SequenceProof& proof, const QString& tree) {
    SequenceReview result;
    result.details << (rule.required ? tr("Required order") : tr("Reference only"));
    result.details << describe(tr("Before the fix"), proof.before, rule.before)
                   << describe(tr("After the fix"), proof.after, rule.after)
                   << describe(tr("Target first"), proof.control, rule.control);
    if (rule.control && (!proof.before || !proof.control || proof.control->tree != tree
        || !proof.before->plan.targetFirst().sameRequest(proof.control->plan))) result.details << tr("Control does not match");
    result.details << tr("Full configuration") + QStringLiteral(" · ") +
        (proof.fullRun ? QStringLiteral("#%1").arg(proof.fullRun) : tr("Not run"));
    assess(rule, proof, tree, result);
    result.details << result.gaps;
    if (!rule.required) {
        result.gaps.clear();
        result.confirmation.clear();
    }
    return result;
}

}  // namespace je
