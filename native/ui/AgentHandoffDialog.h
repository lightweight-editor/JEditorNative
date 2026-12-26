#pragma once

#include "core/AgentHandoff.h"
#include "core/AgentSessions.h"
#include "core/Checkpoints.h"

#include <QDialog>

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

class AgentHandoffDialog final : public QDialog {
    Q_OBJECT

public:
    AgentHandoffDialog(AgentMonitor* monitor, TerminalPanel* terminals, CheckpointQueue* queue, ReviewCommentStore* comments,
                       TestsPanel* tests, QWidget* parent);
    void edit();
    void fillRecent(QMenu* menu, const QString& terminal);
    void addComments(const QList<int>& ids);
    void addFailures(int session, const QList<TestCaseResult>& failures);

signals:
    void pasted(const QString& terminal);
    void reviewRequested(int number, const je::Checkpoint& point, const QList<int>& comments);

private:
    void createHistory(QVBoxLayout* layout);
    void populateHistory();
    QString receiptText(const HandoffReceipt& receipt) const;
    void selectReceipt(int number);
    void reviewChanges(int number);
    void updateHistory();
    void createEditors(QVBoxLayout* layout);
    void createActions(QVBoxLayout* layout);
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
    void prepareFollowUp(const HandoffReceipt& receipt, HandoffPurpose purpose);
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
    QString verification_;
    QString notice_;
    QList<AgentSession> targets_;
    int generation_ = 0;
    QWidget* form_;
    QWidget* historyBar_;
    QComboBox* recent_;
    QLabel* result_;
    QPushButton* original_;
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
