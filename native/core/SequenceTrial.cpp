#include "core/SequenceTrial.h"

#include <QCoreApplication>

#include <algorithm>
#include <utility>

namespace je {
namespace {

QString tr(const char* message) {
    return QCoreApplication::translate("SequenceTrial", message);
}

}  // namespace

bool SequencePlan::valid() const {
    return target >= 0 && target < nodes.size() && nodes.size() <= kLimit
           && std::all_of(nodes.cbegin(), nodes.cend(), validTestNode);
}

SequencePlan SequencePlan::single() const {
    return valid() ? SequencePlan{{nodes.at(target)}, 0, {}} : SequencePlan{};
}

SequencePlan SequencePlan::targetFirst() const {
    if (!valid()) return {};
    SequencePlan result{nodes, 0, {}};
    result.nodes.move(target, 0);
    for (int i : required) {
        if (i != target) result.required.insert(i < target ? i + 1 : i);
    }
    return result;
}

SequencePlan SequencePlan::reduce(bool removeFirst) const {
    if (!valid()) return {};
    QList<int> candidates;
    for (int i = 0; i < target; ++i) {
        if (!required.contains(i)) candidates.append(i);
    }
    const auto midpoint = (candidates.size() + 1) / 2;
    const auto drop = removeFirst ? candidates.first(midpoint) : candidates.sliced(midpoint);
    SequencePlan result;
    for (int i = 0; i < nodes.size(); ++i) {
        if (drop.contains(i)) continue;
        const int next = static_cast<int>(result.nodes.size());
        if (required.contains(i)) result.required.insert(next);
        if (i == target) result.target = next;
        result.nodes.append(nodes.at(i));
    }
    return result;
}

bool SequencePlan::sameRequest(const SequencePlan& other) const {
    return target == other.target && nodes == other.nodes;
}

bool SequencePlan::reductionOf(const SequencePlan& original) const {
    if (!valid() || !original.valid() || target > original.target || nodes.sliced(target) != original.nodes.sliced(original.target))
        return false;
    QSet<int> positions{0};
    for (int i = 0; i < original.target; ++i) {
        QSet<int> next;
        for (const int cursor : std::as_const(positions)) {
            if (!original.required.contains(i)) next.insert(cursor);
            if (cursor < target && original.nodes.at(i) == nodes.at(cursor)) next.insert(cursor + 1);
        }
        positions = std::move(next);
    }
    return positions.contains(target);
}

QList<StepEvidence> sequenceEvidence(const CaseSequence& order, const QList<TestCaseResult>& results,
                                    const QHash<QString, TestConditions>& conditions) {
    QList<StepEvidence> evidence;
    evidence.reserve(order.steps.size());
    for (const auto& step : order.steps) {
        StepEvidence item;
        item.conditions = conditions.value(step.node);
        item.conditions.lines.clear();
        if (step.reportIndex >= 0 && step.reportIndex < results.size()) {
            const auto& test = results.at(step.reportIndex);
            item.line = test.line;
            item.seconds = test.seconds;
            if (step.failureStage() != CaseStage::None) {
                if (const auto location = failureLocation(test.details)) {
                    item.failureFile = location->first;
                    item.failureLine = location->second;
                }
            }
        }
        evidence.append(std::move(item));
    }
    return evidence;
}

int SequenceTrial::targetStep() const {
    if (plan.target < 0 || plan.target >= plan.nodes.size()) return -1;
    const auto& node = plan.nodes.at(plan.target);
    int occurrence = 1;
    for (int i = 0; i < plan.target; ++i) {
        if (plan.nodes.at(i) == node) ++occurrence;
    }
    for (int i = 0; i < sequence.steps.size(); ++i) {
        const auto& step = sequence.steps.at(i);
        if (step.node == node && step.occurrence == occurrence && step.started >= 0) return i;
    }
    return -1;
}

TrialStatus SequenceTrial::status() const {
    if (cancelled) return TrialStatus::Cancelled;
    if (sequence.issue == SequenceIssue::NoEvents) return TrialStatus::Unavailable;
    if (!processComplete || !sequence.complete() || !plan.valid()) return TrialStatus::Incomplete;
    if (plan.nodes != sequence.actual()) return TrialStatus::Reordered;
    if (!sequence.reliable()) return TrialStatus::Skipped;
    if (tree.isEmpty()) return TrialStatus::Changed;
    for (int i = 0; i < sequence.steps.size(); ++i) {
        if (!sequence.steps.at(i).passed()) {
            if (i < plan.target) return TrialStatus::FailedBefore;
            return i == plan.target ? TrialStatus::FailedTarget : TrialStatus::FailedOther;
        }
    }
    return TrialStatus::Passed;
}

bool SequenceTrial::comparable(const SequenceTrial& other) const {
    if (variant != other.variant || !processComplete || !other.processComplete || cancelled || other.cancelled || tree.isEmpty() || tree != other.tree
        || !sequence.reliable() || !other.sequence.reliable() || sequence.actual() != plan.nodes
        || other.sequence.actual() != other.plan.nodes || !plan.valid() || !other.plan.valid()
        || plan.nodes.at(plan.target) != other.plan.nodes.at(other.plan.target)) {
        return false;
    }
    if (evidence.size() != plan.nodes.size() || other.evidence.size() != other.plan.nodes.size()) return false;
    for (int i = 0; i < plan.nodes.size(); ++i) {
        const int j = static_cast<int>(other.plan.nodes.indexOf(plan.nodes.at(i)));
        if (j < 0) continue;
        const auto& left = evidence.at(i).conditions;
        const auto& right = other.evidence.at(j).conditions;
        if (left.pythonVersion.isEmpty() || left.pythonVersion != right.pythonVersion
            || compareRuns(left, right) != Comparison::Same) return false;
    }
    return true;
}

bool SequenceTrial::sameFailure(const SequenceTrial& other) const {
    if (status() != TrialStatus::FailedTarget || other.status() != TrialStatus::FailedTarget || !comparable(other)) return false;
    const auto left = evidence.value(plan.target);
    const auto right = other.evidence.value(other.plan.target);
    return left.failureLine >= 0 && !left.failureFile.isEmpty() && left.failureLine == right.failureLine
           && left.failureFile == right.failureFile
           && sequence.steps.at(plan.target).failureStage() == other.sequence.steps.at(other.plan.target).failureStage();
}

QString stageName(CaseStage stage) {
    switch (stage) {
    case CaseStage::Setup: return tr("Setup");
    case CaseStage::Call: return tr("Test body");
    case CaseStage::Teardown: return tr("Teardown");
    case CaseStage::None: return {};
    }
    return {};
}

QString trialStatusText(TrialStatus status) {
    switch (status) {
    case TrialStatus::Unavailable: return tr("No execution events");
    case TrialStatus::Cancelled: return tr("Cancelled");
    case TrialStatus::Incomplete: return tr("Incomplete");
    case TrialStatus::Reordered: return tr("Different execution order");
    case TrialStatus::Skipped: return tr("Skipped");
    case TrialStatus::Changed: return tr("Version changed or unavailable");
    case TrialStatus::FailedBefore: return tr("Earlier step failed");
    case TrialStatus::FailedTarget: return tr("Target failed");
    case TrialStatus::FailedOther: return tr("Later step failed");
    case TrialStatus::Passed: return tr("Passed");
    }
    return {};
}

}  // namespace je
