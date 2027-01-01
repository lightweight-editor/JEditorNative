#include "ui/WorkflowCheckEvidence.h"

#include "ui/TestsPanel.h"

#include <QCoreApplication>

namespace je {
namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("WorkflowChecks", text);
}

}  // namespace

void WorkflowCheckEvidence::record(const WorkflowCheckRequest& request, const WorkflowCheckOutcome& outcome) {
    using Action = WorkflowCheckAction;
    title = request.title;
    recent = outcome.session;
    summary = outcome.reason;
    if (request.action == Action::Single) {
        single = recent;
        return;
    }
    if (request.action == Action::Control) {
        rule.control = recent;
        return;
    }
    last = {false, outcome.reason, request.attempt, request.tree, recent};
    configuration = request.preview.configuration;
    sources = request.preview.sources;
    full = 0;
    switch (request.action) {
    case Action::Discover:
        source = outcome.passed ? outcome.source : SequenceSample{};
        rule = {};
        single = 0;
        break;
    case Action::Before:
        // 記錄基準時保留先跑過的對照。 / Keep the target-first comparison collected before the baseline.
        rule = {outcome.passed ? recent : 0, 0, rule.control};
        break;
    case Action::After:
        rule.after = outcome.passed ? recent : 0;
        afterSources = sources;
        rule.reviewed.clear();
        break;
    case Action::Full:
        if (outcome.passed) full = recent;
        break;
    case Action::Local:
        last.passed = outcome.passed;
        break;
    default:
        break;
    }
}

WorkflowCheckResult WorkflowCheckEvidence::assess(TestsPanel* tests, const WorkflowCheck& check, const QString& tree,
                                                   const WorkflowCheckPlan& fresh) const {
    using Mode = WorkflowCheck::Mode;
    auto value = last;
    const auto blocked = [&](const QString& reason) {
        value.passed = false;
        value.reason = reason;
        return value;
    };
    if (last.attemptId.isEmpty()) return blocked(tr("Preview and run the local check."));
    if (!fresh.valid()) return blocked(fresh.error);
    if (configuration != fresh.configuration) return blocked(tr("Configuration or files changed. Preview again."));
    if (!tests || tree.isEmpty()) return blocked(tr("Version changed or unavailable"));
    if (check.mode == Mode::Ordered) {
        auto* runs = tests->sequences();
        const auto before = runs->sample(rule.before);
        value.baseline = runs->available(before) && before.trial.sameFailure(before.trial)
                         && before.projectOrder().sameRequest(check.order);
        const auto review = runs->review(rule, tree);
        if (!value.baseline || !review.gaps.isEmpty()) return blocked(review.gaps.isEmpty()
            ? tr("The target failure could not be verified.") : review.gaps.join(u'\n'));
        // 原生面板其他執行不能替代這份工作獲授權的完整重跑。
        // A different run in the same panel cannot replace the authorized full rerun.
        if (afterSources != fresh.sources) return blocked(tr("Run the same order on the current saved version."));
        if (full <= rule.after || before.fullSession != full || before.fullTree != tree)
            return blocked(tr("Run the full configuration on this version."));
    }
    if (last.tree != tree || sources != fresh.sources) return blocked(tr("Version changed or unavailable"));
    if (check.mode == Mode::Local) return value;
    if (!full) return blocked(last.reason);
    const auto* console = tests->consoleForSession(full);
    if (!console || !console->fullPassed() || console->newerFailure() || !console->matches(fresh.commands.last()))
        return blocked(tr("Run the full configuration on this version."));
    value.passed = true;
    return value;
}

}  // namespace je
