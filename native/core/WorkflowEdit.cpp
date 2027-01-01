#include "core/WorkflowEdit.h"

#include "core/WorkflowData_p.h"

#include <algorithm>
#include <utility>

namespace je {
namespace {

void redirect(WorkflowDefinition& plan, const QString& from, const QString& to) {
    for (auto& step : plan.steps) {
        if (to.isEmpty()) step.needs.removeAll(from);
        else {
            for (auto& id : step.needs) {
                if (id == from) id = to;
            }
        }
    }
}

QList<QStringList> stages(const WorkflowDefinition& plan) {
    QList<QStringList> result;
    QSet<QString> done;
    while (done.size() < plan.steps.size()) {
        QStringList ready;
        for (const auto& step : plan.steps) {
            if (done.contains(step.id)) continue;
            if (std::all_of(step.needs.cbegin(), step.needs.cend(), [&](const QString& id) { return done.contains(id); }))
                ready.append(step.id);
        }
        if (ready.isEmpty()) return {};
        result.append(ready);
        for (const auto& id : std::as_const(ready)) done.insert(id);
    }
    return result;
}

}  // namespace

bool renameWorkflowStep(WorkflowDefinition& plan, int index, const QString& id) {
    if (index < 0 || index >= plan.steps.size() || !workflow::validId(id)) return false;
    const auto old = plan.steps.at(index).id;
    if (id == old) return true;
    if (plan.find(id)) return false;
    redirect(plan, old, id);
    plan.steps[index].id = id;
    return true;
}

bool renameWorkflowInput(WorkflowDefinition& plan, int index, const QString& id) {
    if (index < 0 || index >= plan.inputs.size() || !workflow::validId(id)) return false;
    if (plan.inputs.at(index).id == id) return true;
    for (const auto& field : std::as_const(plan.inputs)) {
        if (field.id == id) return false;
    }
    const auto old = "{{input." + plan.inputs.at(index).id + "}}";
    const auto next = "{{input." + id + "}}";
    plan.inputs[index].id = id;
    for (auto& step : plan.steps) {
        step.goal.replace(old, next);
        if (auto* work = std::get_if<WorkflowHandoff>(&step.task)) {
            for (auto& item : work->criteria) item.text.replace(old, next);
        }
    }
    return true;
}

QStringList affectedWorkflowSteps(const WorkflowDefinition& plan, int index) {
    if (index < 0 || index >= plan.steps.size()) return {};
    QStringList result;
    QSet<QString> changed{plan.steps.at(index).id};
    qsizetype count = 0;
    while (count < changed.size()) {
        count = changed.size();
        for (const auto& step : plan.steps) {
            if (changed.contains(step.id)) continue;
            for (const auto& id : step.needs) {
                if (!changed.contains(id)) continue;
                changed.insert(step.id);
                result.append(step.id);
                break;
            }
        }
    }
    return result;
}

int insertWorkflowStep(WorkflowDefinition& plan, int index, WorkflowInsert how) {
    if (plan.steps.size() >= WorkflowLimits::kSteps || index >= plan.steps.size() || index < -1) return -1;
    if (how != WorkflowInsert::Blank && index == -1) return -1;
    QSet<QString> taken;
    for (const auto& step : std::as_const(plan.steps)) taken.insert(step.id);
    WorkflowStep added;
    if (how == WorkflowInsert::Copy) {
        added = plan.steps.at(index);
        added.id = workflowStepId(added.id + "-copy", taken);
    } else if (how == WorkflowInsert::Split) {
        const auto previous = plan.steps.at(index).id;
        added.id = workflowStepId(previous + "-next", taken);
        added.needs = {previous};
        redirect(plan, previous, added.id);
    } else added.id = workflowStepId("step", taken);
    plan.steps.insert(index + 1, added);
    return index + 1;
}

bool removeWorkflowStep(WorkflowDefinition& plan, int index, bool detach) {
    if (index < 0 || index >= plan.steps.size()) return false;
    if (!detach && !affectedWorkflowSteps(plan, index).isEmpty()) return false;
    const auto id = plan.steps.at(index).id;
    plan.steps.removeAt(index);
    if (detach) redirect(plan, id, {});
    return true;
}

WorkflowPreview previewWorkflow(const WorkflowDefinition& plan, const QString& project, const QList<WorkflowSource>& sources) {
    WorkflowPreview preview;
    if (!sources.isEmpty()) {
        preview.error = verifyWorkflowSources(sources);
        preview.sourceChanged = !preview.error.isEmpty();
    }
    if (preview.error.isEmpty()) preview.error = workflowProblem(plan);
    if (preview.error.isEmpty()) preview.error = workflow::projectProblem(plan, project, preview.missing);
    if (preview.error.isEmpty()) {
        preview.json = workflow::canonical(plan);
        preview.stages = stages(plan);
    }
    return preview;
}

}  // namespace je
