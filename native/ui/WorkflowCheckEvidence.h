#pragma once

#include "ui/WorkflowCheckJob.h"

namespace je {

struct WorkflowCheckEvidence {
    SequenceSample source;
    SequenceRule rule;
    QByteArray configuration;
    QByteArray sources;
    QByteArray afterSources;
    QString title;
    QString summary;
    WorkflowCheckResult last;
    int full = 0;
    int single = 0;
    int recent = 0;

    void record(const WorkflowCheckRequest& request, const WorkflowCheckOutcome& outcome);
    WorkflowCheckResult assess(TestsPanel* tests, const WorkflowCheck& check, const QString& tree,
                                const WorkflowCheckPlan& fresh) const;
};

}  // namespace je
