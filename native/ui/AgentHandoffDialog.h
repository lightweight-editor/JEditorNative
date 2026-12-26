#pragma once

#include "core/AgentHandoff.h"
#include "core/AgentSessions.h"
#include "core/Checkpoints.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QListWidget;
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
    void addComments(const QList<int>& ids);
    void addFailures(int session, const QList<TestCaseResult>& failures);

signals:
    void pasted(const QString& terminal);

private:
    struct Receipt {
        int number = 0;
        QString terminal;
        QDateTime time;
        QList<int> comments;
        std::optional<Checkpoint> point;
    };
    void createEditors(QVBoxLayout* layout);
    void createActions(QVBoxLayout* layout);
    void refreshTargets();
    void populate();
    void clearDraft();
    void updatePreview();
    QString problem() const;
    void setBusy(bool busy);
    void paste(bool checkpoint);
    void confirm(std::optional<Checkpoint> point);
    void reviewLast();
    void includeComments(const QList<int>& ids);

    AgentMonitor* monitor_;
    TerminalPanel* terminals_;
    CheckpointQueue* queue_;
    ReviewCommentStore* comments_;
    TestsPanel* tests_;
    const QString project_;
    HandoffDraft draft_;
    Receipt last_;
    bool reviewing_ = false;
    QString verification_;
    QString notice_;
    QList<AgentSession> targets_;
    int generation_ = 0;
    QWidget* form_;
    QLabel* receipt_;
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
