#pragma once

#include "core/WorkflowCheckPlan.h"

#include <QWidget>

#include <functional>
#include <memory>

namespace je {

class TestsPanel;

enum class WorkflowCheckStatus { NotStarted, Cancelled, Failed, Unverified, Passed };

struct WorkflowCheckResult {
    bool passed = false;
    QString reason;
    QString attemptId;
    QString tree;
    int session = 0;
    bool baseline = false;
};

class WorkflowChecks final : public QWidget {
    Q_OBJECT

public:
    using Context = std::function<WorkflowCheckContext()>;
    using Results = QHash<QString, WorkflowCheckResult>;

    WorkflowChecks(TestsPanel* tests, Context context, QWidget* parent = nullptr);
    ~WorkflowChecks() override;

    // 只有試排轉為正式執行時保留本機配對。 / Carry bindings only from preview into a new run.
    void setRun(const QString& runId, const WorkflowDefinition& plan, bool keepBindings = false);
    void reset();
    void selectStep(const QString& stepId, bool ready, bool active);
    void setActive(bool active);
    bool allBound() const;
    QString bindingProblem() const;
    bool busy() const;
    void cancel();

    // 等到進度寫入成功才能交付嘗試 ID。空 ID 代表拒絕。 / Pass an attempt ID only after saving. An empty ID refuses.
    void authorize(quint64 token, const QString& attemptId, const QString& tree);
    void verify(const QString& tree, QObject* lifetime, std::function<void(Results)> done);

signals:
    void launchRequested(const QString& stepId, bool baseline, quint64 token);
    void settled(const QString& stepId, const QString& attemptId, bool baseline, bool passed, const QString& reason,
                 int session, je::WorkflowCheckStatus status);
    void changed();
    void showTestsRequested();
    void editConfigsRequested();

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace je

Q_DECLARE_METATYPE(je::WorkflowCheckStatus)
