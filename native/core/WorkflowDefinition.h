#pragma once

#include "core/HandoffTeam.h"
#include "core/SequenceTrial.h"

#include <variant>

namespace je {

struct WorkflowInput {
    QString id;
    QString label;
};

struct WorkflowCriterion {
    QString id;
    QString text;
};

struct WorkflowHandoff {
    PartRole role = PartRole::Fix;
    QStringList scope = {};
    QList<WorkflowCriterion> criteria = {};
};

struct WorkflowCheck {
    enum class Mode { Local, Full, Ordered };
    QString slot;
    Mode mode = Mode::Local;
    SequencePlan order = {};
};

struct WorkflowStep {
    QString id;
    QString goal;
    QStringList needs = {};
    std::variant<std::monostate, WorkflowHandoff, WorkflowCheck> task = {};
    const WorkflowHandoff* handoff() const { return std::get_if<WorkflowHandoff>(&task); }
    const WorkflowCheck* check() const { return std::get_if<WorkflowCheck>(&task); }
};

struct WorkflowDefinition {
    QString id;
    QString name;
    QList<WorkflowInput> inputs = {};
    QList<WorkflowStep> steps = {};

    const WorkflowStep* find(const QString& key) const {
        for (const auto& step : steps) {
            if (step.id == key) return &step;
        }
        return nullptr;
    }
};

}  // namespace je
