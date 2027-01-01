#pragma once

#include "core/WorkflowSession.h"
#include "core/WorkflowExchange.h"
#include "ui/WorkflowChecks.h"
#include "ui/WorkflowLink.h"

#include <QDialog>

class QAction;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class QVBoxLayout;

namespace je {

class WorkflowShelf;
class WorkflowShareDialog;

class AgentWorkflows final : public QDialog {
    Q_OBJECT

public:
    AgentWorkflows(QString project, QString config, AgentHandoffDialog* handoff, TestsPanel* tests,
                   WorkflowChecks::Context context, QWidget* parent);
    void display(const QString& step = {});
    void openIssue(const QString& key);
    QList<CollaborationIssue> issues() const;
    void shutdown();
    bool canLeave();

signals:
    void changed();
    void showTestsRequested();
    void editConfigsRequested();
    void worktreesRequested();
    void agentsRequested();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void done(int result) override;

private:
    using Action = WorkflowAction;
    using Outcome = WorkflowOutcome;
    using Status = WorkflowStatus;
    using State = WorkflowState;
    using Plan = WorkflowDefinition;
    using Checked = std::function<void(bool)>;
    enum class Command {
        Stage, WorkPlan, FinishStage, TakeOver, Return, Review, Tests, Integrate, ShowTransfer,
        Share, Reply, Resolve, Mcp, Agents, Trees, Edit, Copy, Export, Recover, Locate,
        Pause, Cancel, Retry, Release, Remove
    };
    struct Confirmation {
        QString attempt;
        WorkflowEvidence evidence;
        bool linked = false;
        bool retired = false;
        std::optional<IntegrationReport> report;
    };

    void createBoard(QVBoxLayout* layout);
    void createActions(QVBoxLayout* layout);
    void bindActions(QMenu* menu);
    void connectSession();
    void connectChecks();
    void layoutDetails(bool details);
    void notice(const QString& text);
    QString selected() const;
    const WorkflowStep* current() const;
    const WorkflowRun& run() const { return session_->run(); }
    bool previewing() const;
    bool editable() const;
    bool busy() const;
    void reset();
    void loadPlan(const Plan& original, Plan expanded, bool keepBindings = false);
    void preview(const Plan& original);
    void openRun(const QString& id);
    void restore();
    void start();
    void togglePause();
    void cancelRun();
    void removeRun();
    void release();
    bool leave();
    void recover();
    void markDirty();
    void refresh(Checked done = {});
    void sampled(WorkflowSnapshot snapshot, WorkflowChecks::Results results);
    void derive();
    void render();
    void updateRow();
    void fillRows();
    void select(const QString& step);
    void refreshCommands();
    QString details(const WorkflowStep& step) const;
    QStringList reasons(const WorkflowStep& step) const;
    QString attempts(const QString& id) const;
    std::optional<Command> primaryCommand() const;
    void primary();
    void preparePhase(bool selectedOnly = false);
    void finishStage();
    void detach();
    void takeOver(const QString& id, const QString& tree = {}, Checked done = {});
    void confirmStep(const QString& id);
    void returnStep(const QString& id);
    void acceptRun();
    void launch(const QString& id, bool baseline, quint64 token);
    void settled(const QString& id, const QString& attempt, bool baseline, bool passed, const QString& reason,
                 int session, WorkflowCheckStatus status);
    void reserve(const QString& step, const QString& tree, WorkflowLink::Resume resume);
    void openHandoff();
    QString coordinationProblem(const QString& id) const;
    bool exportStillMatches(const QString& id, const WorkflowPacket& packet) const;
    void sendPacket();
    void writePacket(const QString& id, const WorkflowPacket& packet, const QString& path, const QString& attachment);
    void readReply();
    void resolveReplies();
    QStringList replyDetails(const QString& id) const;
    QStringList replyIssues(const QString& id) const;
    const WorkflowAttempt* lastExport(const QString& id) const;
    QStringList sharedEdits() const;
    QStringList integrationIssues() const;
    std::optional<IntegrationReport> stepReport(const QString& id, bool native) const;
    void shareStep();
    void revoke();

    const QString project_;
    const QString config_;
    AgentHandoffDialog* handoff_;
    WorkflowSession* session_;
    WorkflowLink* link_;
    WorkflowChecks* checks_;
    WorkflowShelf* shelf_;
    QPointer<WorkflowShareDialog> share_;
    QTabWidget* tabs_;
    QWidget* page_;
    QLabel* heading_;
    QLabel* status_;
    QPushButton* ready_;
    QPushButton* accept_;
    QPushButton* refresh_;
    QPushButton* back_;
    QTreeWidget* rows_;
    QTabWidget* details_;
    QPlainTextEdit* info_;
    QPlainTextEdit* log_;
    QMap<Command, QAction*> commands_;

    Plan original_;
    Plan plan_;
    WorkflowBoard board_;
    WorkflowSample sample_;
    WorkflowSnapshot snapshot_;
    WorkflowChecks::Results verified_;
    QMap<QString, WorkflowEvidence> evidence_;
    QMap<QString, Confirmation> confirmations_;
    QMap<QString, WorkflowExchange> inbox_;
    QMap<QString, QString> replyErrors_;
    QMap<QString, QString> reasons_;
    QString lastStep_;
    quint64 generation_ = 0;
    bool loading_ = false;
    bool dirty_ = true;
    bool compact_ = false;
    bool detailsOpen_ = false;
    bool closing_ = false;
    bool stopping_ = false;
    bool checkFinished_ = false;
};

}  // namespace je
