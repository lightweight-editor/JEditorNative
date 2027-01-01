#pragma once

#include "core/WorkflowDefinition.h"

#include <QDateTime>
#include <QJsonObject>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace je {

struct WorkflowSummary {
    QString stepId;
    QString version;
    QString attemptId;
    QList<WorkflowCriterion> items;
};

struct WorkflowProgress {
    QString itemId;
    int revision = 0;
    QString status;
    QString note;
};

// 未展開的輸入只留標記。空字串表示不可分享。
// Replace input references with a marker. Withhold the whole field on an empty result.
QString workflowShareText(QString text);

class WorkflowShare final {
public:
    static constexpr int kMaxMinutes = 60;
    static std::shared_ptr<WorkflowShare> prepare(const QString& root, const QString& runId, const WorkflowSummary& summary, const QDateTime& expires);
    std::optional<QList<WorkflowProgress>> progress() const;

    // 背景準備完成後，仍須由原來的視窗開放。關閉或換手立即失效。
    // Only the original dialog may activate a prepared share. Closing or handing over invalidates it immediately.
    bool activate();
    void revoke();

private:
    struct Lease;
    explicit WorkflowShare(std::unique_ptr<Lease> lease);
    ~WorkflowShare();
    std::unique_ptr<Lease> lease_;
};

bool isMcpWorkflowTool(const QString& name);
void answerMcpWorkflow(QObject* context, const QString& root, const QString& name, const QJsonObject& arguments,
                       std::function<void(const QJsonObject&)> reply, std::shared_ptr<std::atomic_bool> cancel = {});

}  // namespace je
