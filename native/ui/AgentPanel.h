#pragma once

#include "core/AgentConversations.h"
#include "core/AssignmentReview.h"
#include "core/RunningAgents.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QWidget>

#include <functional>

class QAction;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QTabWidget;
class QToolButton;
class QTreeWidget;

namespace je {

class AgentConversationsView;
class AgentLimitWatch;
class AgentMonitor;
enum class IconId;
class AgentUsageView;
class AgentWatch;

/// 代理工具視窗：上面是額度，中間是執行中的代理、以前的對話與所有視窗待處理的回合，下面是用量。
/// The Agents tool window. Between limits and usage are running agents, past conversations and pending turns across windows.
class AgentPanel final : public QWidget {
    Q_OBJECT

public:
    AgentPanel(AgentMonitor* monitor, AgentWatch* watch, AgentLimitWatch* limits, const QString& configFolder, QWidget* parent = nullptr);

    void setProject(const QString& root);
    using Handoffs = QList<QPair<int, QString>>;
    void setHandoffLookup(std::function<Handoffs(const QString&)> lookup);
    void refreshHandoffs();
    void setTeamSummary(const QString& text);
    void setCollaboration(std::function<QList<CollaborationIssue>()> issues, std::function<void(const QString&)> open);

signals:
    void teamRequested();
    void transferRequested();
    void handoffRequested();
    void workflowRequested();
    void handoffActivated(const je::AgentSession& agent, int number, bool tests);
    void recentRequested(QMenu* menu, const QString& terminal);
    void startRequested();
    void worktreesRequested();
    void showRequested(const je::AgentSession& agent);
    void pendingRequested(const je::AgentSession& agent);
    void interruptRequested(const je::AgentSession& agent);
    void restRequested(const je::ListedAgent& agent);
    void reviewRequested(const je::AgentSession& agent);
    void sendRequested(const je::AgentSession& agent, const QString& text);
    void claudeLimitsRequested();
    void resumeRequested(const je::PastConversation& conversation);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QToolButton* addButton(const QString& text, IconId icon, const char* name);
    QWidget* createAgents();
    QWidget* createPending();
    QWidget* createCollaboration(QWidget* parent);
    void showCollaboration();
    QWidget* pendingFilters(QWidget* page);
    QHBoxLayout* pendingActions(QWidget* page);
    void showPending();
    void renderPending(const QList<AgentSession>& queue);
    void resolveWorktrees(const QList<AgentSession>& queue);
    QString pendingGroup(const AgentSession& agent, int index) const;
    void updatePendingActions();
    void pendingMenu(const QPoint& point);
    AgentSession selectedTurn() const;
    void restoreMenu();
    void linkMenu();
    Handoffs candidates(const AgentSession& agent) const;
    QString linkedStatus(const AgentSession& agent) const;
    void useHandoff(const AgentSession& expected, int number, bool link, bool tests);
    void resetPending();
    QString pendingText(const AgentSession& agent) const;
    void connectAgents();
    void take();
    void showAgents();
    void showRow(int row, const ListedAgent& agent);
    void showResting(int row, const PastConversation& conversation);
    void showTotal();
    void updateButtons();
    void send();
    void showRest(const ListedAgent* agent, bool here);
    void go();
    const AgentSession* current() const;
    const ListedAgent* currentAgent() const;
    const PastConversation* currentResting() const;

    AgentMonitor* monitor_;
    AgentWatch* watch_;
    AgentLimitWatch* limits_;
    /// 清單先列執行中的，再列休息中的 / The list shows those that run, then those that rest.
    QList<ListedAgent> agents_;
    QList<PastConversation> resting_;
    QTabWidget* pages_;
    QLabel* total_;
    QListWidget* list_;
    QListWidget* pending_;
    QString project_;
    int pendingGeneration_ = 0;
    QList<QComboBox*> filters_;
    QComboBox* grouping_;
    QToolButton* later_;
    QToolButton* restore_;
    QToolButton* link_;
    QToolButton* openReview_;
    QToolButton* openTests_;
    QLabel* hidden_;
    QSet<QString> deferred_;
    QHash<QString, int> links_;
    QHash<QString, QString> worktrees_;
    std::function<Handoffs(const QString&)> lookup_;
    QLabel* nothingPending_;
    QToolButton* teamButton_ = nullptr;
    QWidget* collaboration_ = nullptr;
    QComboBox* issueOrder_ = nullptr;
    QTreeWidget* issues_ = nullptr;
    std::function<QList<CollaborationIssue>()> issueList_;
    std::function<void(const QString&)> openIssue_;
    QLabel* empty_;
    QToolButton* show_;
    QToolButton* interrupt_;
    QToolButton* rest_;
    QAction* forget_;
    QToolButton* review_;
    QLineEdit* message_;
    QToolButton* send_;
    AgentUsageView* usage_;
    AgentConversationsView* conversations_;
};

}  // namespace je
