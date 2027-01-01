#pragma once

#include "core/WorkflowAssignments.h"
#include "core/WorktreeComparison.h"

#include <QObject>
#include <QPointer>
#include <functional>
#include <memory>

namespace je {

class AgentHandoffDialog;

struct WorkflowDelivery {
    QString tree;
    std::function<bool()> current;
    std::function<void(int)> finished;
    int receipt = 0;

    ~WorkflowDelivery() { if (finished) finished(receipt); }
};

struct WorkflowSnapshot {
    QString tree;
    IntegrationFreshness freshness;
    std::optional<IntegrationReport> integration;
    QStringList pending;
    QStringList sources;

    std::optional<IntegrationReport> forScope(const QStringList& scope) const;
};

struct WorkflowEvidence {
    QStringList gaps;
    QStringList details;
    QList<int> receipts;
    QStringList owners;
    bool usesIntegration = false;
    QMap<int, QString> commentRounds;
    QList<SequenceRule> orders;
    QMap<int, QDateTime> reviews;
    bool operator==(const WorkflowEvidence&) const = default;
};

class WorkflowLink final : public QObject {
    Q_OBJECT

public:
    using Resume = std::function<void(std::shared_ptr<WorkflowDelivery>)>;
    using Reserve = std::function<void(const QString& step, const QString& tree, Resume)>;
    using TakeOver = std::function<void(const QString& step, const QString& tree, std::function<void(bool)>)>;

    WorkflowLink(AgentHandoffDialog* dialog, QObject* parent);
    void sample(QObject* context, std::function<void(WorkflowSnapshot)> done);
    WorkflowEvidence evidence(const QString& id, const WorkflowSnapshot& sample) const;
    WorkflowEvidence recheckRetired(WorkflowEvidence proof, const QString& tree, bool takenOver) const;
    HandoffDraft context() const;
    WorkflowDefinition suggestedTemplate() const;
    QString stage(const WorkflowDefinition& plan, const QStringList& ids, const QString& includeContextFor);
    QString prepare(const QString& step, const QString& tree);
    void openPlan(const QString& step);
    void review(const QString& step, bool tests);
    void requestChanges(const QString& step);
    bool canTakeLocally(const QString& step) const;
    bool takeLocally(const QString& step);
    void checkIntegration();
    QStringList steps() const { return assignments_.rows.keys(); }
    bool linked(const QString& id) const { return assignments_.rows.contains(id); }
    QStringList issues(const QString& step) const;
    QString prepareExport(WorkflowStep& step, const QString& tree) const;
    bool hasStage() const { return !assignments_.rows.isEmpty(); }
    bool canRetire() const;
    void retire();
    void resetAuthors() { authors_.clear(); }

    Reserve reserve;
    TakeOver takeOver;

signals:
    void endingStage();

private:
    friend class AgentHandoffDialog;
    QString draftStep() const;
    void end();
    void addStop(int part);
    bool confirmReviewer(const QString& step, const QString& terminal, const QString& agent) const;
    void record(const QString& step, int receipt);

    QPointer<AgentHandoffDialog> dialog_;
    WorkflowAssignments assignments_;
    QMap<int, QString> receipts_;
    QString stopOwner_;
    QList<HandoffItem> stopItems_;
    std::function<bool()> currentStop_;
    QSet<QString> authors_;
};

}  // namespace je
