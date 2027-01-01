#pragma once

#include "core/AgentHandoff.h"
#include "core/AgentSessions.h"
#include "core/Checkpoints.h"
#include "core/HandoffTeam.h"

#include <QDialog>
#include <QPointer>
#include <functional>
#include <memory>

class QComboBox;
class QLabel;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;

namespace je {

class AgentMonitor;
class ReviewCommentStore;
class TerminalPanel;
class TestsPanel;
class WorkflowLink;
struct WorkflowDelivery;
struct Coordination;
struct HandoffTransfer;
struct IntegrationReport;
struct IntegrationFreshness;

class AgentHandoffDialog final : public QDialog {
    Q_OBJECT

public:
    AgentHandoffDialog(AgentMonitor* monitor, TerminalPanel* terminals, CheckpointQueue* queue, ReviewCommentStore* comments,
                       TestsPanel* tests, QWidget* parent);
    void edit();
    void openTransfer();
    bool canCloseTransfer();
    void openTeam();
    QString teamSummary() const;
    QList<CollaborationIssue> collaborationIssues() const;
    void openCollaborationIssue(const QString& key);
    void invalidateTeamReview();
    void setIntegration(const IntegrationReport& report);
    QString integrationOwner(const ChangeRef& ref) const;
    QString integrationImpact(const ChangeRef& ref) const;
    void setBranchProvider(std::function<QString()> provider) { branch_ = std::move(provider); }
    QString branch() const { return branch_ ? branch_() : QString(); }
    void fillRecent(QMenu* menu, const QString& terminal);
    void addComments(const QList<int>& ids);
    void useWorkflow(const QList<int>& ids, const QString& path);
    void addFailures(int session, const QList<TestCaseResult>& failures);
    void addSequence(int session, const QString& text, bool split);
    QStringList sequenceReferences(int session) const;
    void addCoordination(const Coordination& selection);
    void addDebugStop(const QString& text, std::function<bool()> current);
    void expireDebugStop(bool ended);
    void rememberReview(int number, const QString& tree, const QDateTime& when);
    void inspected(int number, const QString& tree, int unseen, int outside, int reconsider);
    QList<QPair<int, QString>> candidates(const QString& terminal) const;
    void openReceipt(int number, bool tests);
    void setUnsavedCheck(std::function<bool()> check) { unsaved_ = std::move(check); }

signals:
    void pasted(const QString& terminal);
    void locationRequested(const QString& path, int line);
    void reviewRequested(const je::HandoffReceipt& receipt);
    void testsRequested();
    void compareRequested();
    void receiptsChanged();
    void workflowRequested();

private:
    void appendSequenceIssues(QList<CollaborationIssue>& rows) const;
    void openSequenceIssue(const QString& key);
    struct Handover {
        Reassignment request;
        HandoffTeam candidate;
        int destination;
        QStringList evidence;
    };
    friend struct HandoffTransfer;
    friend class HandoffReplies;
    friend class WorkflowLink;
    bool prepareReturn(HandoffDraft draft, std::function<QString()> changed, std::function<void(int)> pastedCallback,
                       std::function<QString()> checkFiles = {});
    void clarify(const QString& source, const QString& question);
    void editQuestion(int index, const QString& source, const QString& question);
    void compareExcerpt(const QString& excerpt);
    void showOpinions(const QString& excerpt, int row);
    void prepareAnswer(int question, int part, bool criterion);
    void openPlan(int part, int scope = -1, int row = -1);
    void showTeam(QString tree, int part, int scope, int row, bool splitSequence = false);
    void seedSequenceParts(HandoffTeam& plan) const;
    bool sequencesReady(const QString& tree = {}) const;
    void offerDraft(std::optional<Checkpoint> point);
    void offerValidated(std::optional<Checkpoint> point, std::shared_ptr<WorkflowDelivery> delivery);
    void prepareScopeUpdate(int part);
    void reassignPart(int part, const QString& tree);
    void acceptHandover(const Handover& preview, const QString& tree);
    void applyHandover(const Handover& preview, const QString& tree);
    void restartEvidence(const Handover& preview);
    QSet<int> unfinished(int part, const QString& tree) const;
    QStringList handoverEvidence(int part, const QString& tree) const;
    QString assignmentProblem() const;
    const HandoffTeam& proposedTeam() const;
    void releaseHandoffs(QList<int> released, const QList<int>& previousLocal = {});
    QString linkSummary(bool project) const;
    void opinions();
    void checkTeam();
    void showTeamCheck(const QString& tree, bool integrationValid, int focusRow = -1);
    void recordTeamDecision(HandoffTeam work, TeamDecision decision, bool ready);
    void checkGapDraft(HandoffTeam work, int row, const QString& tree, const QStringList& evidence);
    void returnGaps(int row, const QString& tree, bool current);
    void preparePart(int index, const QString& tree);
    void sampleTeam(std::function<void(const QString&, bool)> ready);
    void sampleSaved(QObject* context, std::function<void(const QString&, IntegrationFreshness)> ready);
    void chooseTeamActions(QVBoxLayout* layout);
    void verifyPart(std::optional<Checkpoint> point);
    void verifyPartTree(std::optional<Checkpoint> point);
    bool eligibleReviewer(const AgentSession& agent) const;
    void createHistory(QVBoxLayout* layout);
    void populateHistory();
    QString receiptText(const HandoffReceipt& receipt) const;
    void selectReceipt(int number);
    void reviewChanges(int number);
    void updateHistory();
    void editTerms();
    void assess();
    void showAssessment(int number, const QString& tree);
    void inspectSavedTree(std::function<void(const QString&)> done);
    void followUps();
    void validateComparison(std::optional<Checkpoint> point);
    void verifySource(std::optional<Checkpoint> point);
    bool acceptAddition(const QString& text);
    void createEditors(QVBoxLayout* layout);
    void createActions(QVBoxLayout* layout);
    void trackTests();
    void refreshTargets();
    void populate();
    void clearDraft();
    void updatePreview();
    QString problem() const;
    void setBusy(bool busy);
    void paste(bool checkpoint);
    void verifyBeforePaste(std::optional<Checkpoint> point);
    void confirm(std::optional<Checkpoint> point);
    void recordPaste(const AgentSession& target, const std::optional<Checkpoint>& point);
    void startFollowUp(HandoffPurpose purpose);
    void includeUnfinished(const HandoffReceipt& receipt, const QString& tree);
    void prepareFollowUp(const HandoffReceipt& receipt, HandoffPurpose purpose, const QString& tree = {});
    void includePaths(const Checkpoint& point);
    void includeComments(const QList<int>& ids);

    AgentMonitor* monitor_;
    TerminalPanel* terminals_;
    CheckpointQueue* queue_;
    ReviewCommentStore* comments_;
    TestsPanel* tests_;
    const QString project_;
    HandoffDraft draft_;
    HandoffHistory history_;
    HandoffTeam team_;
    QPointer<WorkflowLink> workflow_;
    std::optional<Handover> handover_;
    quint64 activeRevision_ = 0;
    std::optional<AgentSession> requestedTarget_;
    int activePart_ = -1;
    QString activeVersion_;
    std::function<bool()> gapsUnchanged_;
    std::function<QString()> replyGuard_;
    std::function<void(int)> onDelivery_;
    std::function<QString()> verifyFiles_;
    QString teamTree_;
    std::shared_ptr<HandoffTransfer> transfer_;
    std::shared_ptr<IntegrationReport> integration_;
    std::function<QString()> branch_;
    std::shared_ptr<Coordination> comparison_;
    std::function<bool()> currentStop_;
    std::function<bool()> unsaved_;
    int verificationRevision_ = 0;
    QString verification_;
    QString notice_;
    QList<AgentSession> targets_;
    int generation_ = 0;
    QWidget* form_;
    QWidget* historyBar_;
    QComboBox* recent_;
    QLabel* result_;
    QPushButton* original_;
    QPushButton* followUps_;
    QPushButton* compare_;
    QPushButton* changes_;
    QPushButton* return_;
    QComboBox* recipient_;
    QPlainTextEdit* goal_;
    QListWidget* items_;
    QPlainTextEdit* body_;
    QPlainTextEdit* preview_;
    QLabel* status_;
    QPushButton* review_;
    QPushButton* clear_;
    QPushButton* copy_;
    QPushButton* paste_;
    QPushButton* checkpoint_;
};

}  // namespace je
