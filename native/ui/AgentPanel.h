#pragma once

#include "core/AgentSessions.h"

#include <QList>
#include <QString>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QListWidget;
class QToolButton;

namespace je {

class AgentMonitor;
enum class IconId;
class AgentUsageView;

/// 代理工具視窗：上面是每個代理在做什麼，可以啟動、交代事情、中斷、跳到終端機與審查；下面是用量。
/// The Agents tool window. The upper part shows what each agent is doing, to start one, tell it something, interrupt it, go to its
/// terminal or review its changes. The lower part shows what they used.
class AgentPanel final : public QWidget {
    Q_OBJECT

public:
    /// 只有這個視窗的終端機裡的代理才能操控 / Only agents in this window's terminals can be controlled.
    using IsHere = std::function<bool(const AgentSession&)>;

    AgentPanel(AgentMonitor* monitor, IsHere isHere, const QString& configFolder, QWidget* parent = nullptr);

    void setProject(const QString& root);

signals:
    void startRequested();
    void worktreesRequested();
    void showRequested(const je::AgentSession& agent);
    void interruptRequested(const je::AgentSession& agent);
    void reviewRequested(const je::AgentSession& agent);
    void sendRequested(const je::AgentSession& agent, const QString& text);
    void claudeLimitsRequested();

private:
    QToolButton* addButton(const QString& text, IconId icon, const char* name);
    QWidget* createAgents();
    void connectAgents();
    void showAgents();
    void updateButtons();
    void send();
    const AgentSession* current() const;

    AgentMonitor* monitor_;
    IsHere isHere_;
    /// 這個專案的在前 / Those of this project come first.
    QList<AgentSession> agents_;
    QListWidget* list_;
    QLabel* empty_;
    QToolButton* show_;
    QToolButton* interrupt_;
    QToolButton* review_;
    QLineEdit* message_;
    QToolButton* send_;
    AgentUsageView* usage_;
};

}  // namespace je
