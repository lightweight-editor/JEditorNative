#pragma once

#include "ui/SequenceRuns.h"
#include "ui/WorkflowChecks.h"

namespace je {

class ConsoleProcess;

enum class WorkflowCheckAction { Local, Discover, Before, Single, Control, After, Full };

struct WorkflowCheckRequest {
    QString step;
    WorkflowCheck check;
    WorkflowCheckBinding binding;
    WorkflowCheckAction action = WorkflowCheckAction::Local;
    SequenceSample source;
    QString title;
    WorkflowCheckPlan preview;
    QString tree;
    QString attempt;

    bool baseline() const;
    SequencePlan order() const;
};

struct WorkflowCheckOutcome {
    bool passed = false;
    QString reason;
    int session = 0;
    WorkflowCheckStatus status = WorkflowCheckStatus::NotStarted;
    SequenceSample source;
};

class WorkflowCheckJob final : public QObject {
public:
    using Finished = std::function<void(const WorkflowCheckRequest&, const WorkflowCheckOutcome&)>;

    WorkflowCheckJob(TestsPanel* tests, WorkflowChecks::Context context, WorkflowCheckRequest request,
                     QObject* parent, Finished finished);
    ~WorkflowCheckJob() override;

    void start();
    void cancel();
    void pause() { paused_ = true; }
    const QString& step() const { return request_.step; }

private:
    void sample();
    void validate(const WorkflowCheckContext& project);
    void run(const RunCommand& command);
    void runTests(const RunCommand& command);
    void testEnded(int session);
    void sequenceEnded(int session, bool full);
    void complete(bool passed, const QString& reason);
    void finish(bool passed, const QString& reason, WorkflowCheckStatus status = WorkflowCheckStatus::Unverified);

    QPointer<TestsPanel> tests_;
    WorkflowChecks::Context context_;
    WorkflowCheckRequest request_;
    WorkflowCheckOutcome outcome_;
    Finished finished_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    QPointer<ConsoleProcess> process_;
    qsizetype next_ = 0;
    bool paused_ = false;
    bool sequence_ = false;
    bool launched_ = false;
};

}  // namespace je
