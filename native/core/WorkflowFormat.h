#pragma once

#include "core/WorkflowDefinition.h"
#include "core/WorkflowSensitive.h"

#include <optional>

namespace je {

struct WorkflowRead {
    std::optional<WorkflowDefinition> plan;
    QString error;
};

struct WorkflowLimits {
    static constexpr int kSources = 16;
    static constexpr int kBytes = 256 * 1024;
    static constexpr int kTotalBytes = 1024 * 1024;
    static constexpr int kDepth = 16;
    static constexpr int kInputs = 16;
    static constexpr int kSteps = 64;
    static constexpr int kNeeds = 16;
    static constexpr int kScope = 32;
    static constexpr int kCriteria = 32;
    static constexpr int kLabel = 120;
    static constexpr int kText = 1024;
    static constexpr int kId = 48;
};

// 提供專案時會核對路徑，只能在背景工作執行緒呼叫。
// With a project these check paths on disk. Call on a worker in that case.
WorkflowRead decodeWorkflow(const QByteArray& bytes, const QString& project = {});
QString workflowProblem(const WorkflowDefinition& plan, const QString& project = {});

// 不合法的定義沒有可攜的 JSON 或摘要。
// Invalid definitions have neither portable JSON nor a digest.
QByteArray encodeWorkflow(const WorkflowDefinition& plan);
QByteArray workflowDigest(const WorkflowDefinition& plan);

}  // namespace je
