#pragma once

#include "core/AgentConversations.h"
#include "core/RunningAgents.h"

#include <QList>
#include <QString>
#include <QWidget>

class QAction;
class QLabel;
class QLineEdit;
class QListWidget;
class QTabWidget;
class QToolButton;

namespace je {

class AgentConversationsView;
class AgentLimitWatch;
class AgentMonitor;
enum class IconId;
class AgentUsageView;
class AgentWatch;

/// 代理工具視窗：最上面是每個代理的方案還剩多少；中間是每個代理在做什麼，可以啟動、交代事情、中斷、跳到終端機與審查，另一頁是以前的對話；下面是用量。
/// The Agents tool window. On top is what is left of each agent's plan. The middle shows what each agent is doing, to start one, tell it
/// something, interrupt it, go to its terminal or review its changes, with earlier conversations on a second page. The lower part shows what
/// they used.
class AgentPanel final : public QWidget {
    Q_OBJECT

public:
    AgentPanel(AgentWatch* watch, AgentLimitWatch* limits, const QString& configFolder, QWidget* parent = nullptr);

    void setProject(const QString& root);

signals:
    void startRequested();
    void worktreesRequested();
    void showRequested(const je::AgentSession& agent);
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

    AgentWatch* watch_;
    AgentLimitWatch* limits_;
    /// 清單先列執行中的，再列休息中的 / The list shows those that run, then those that rest.
    QList<ListedAgent> agents_;
    QList<PastConversation> resting_;
    QTabWidget* pages_;
    QLabel* total_;
    QListWidget* list_;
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
