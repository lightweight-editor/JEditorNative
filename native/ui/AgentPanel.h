#pragma once

#include "core/RunningAgents.h"

#include <QList>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class QLabel;
class QLineEdit;
class QListWidget;
class QTimer;
class QToolButton;

namespace je {

class AgentLimitWatch;
class AgentMonitor;
enum class IconId;
class AgentUsageView;

/// 代理工具視窗：最上面是每個代理的方案還剩多少；中間是每個代理在做什麼，可以啟動、交代事情、中斷、跳到終端機與審查；下面是用量。
/// The Agents tool window. On top is what is left of each agent's plan. The middle shows what each agent is doing, to start one, tell it
/// something, interrupt it, go to its terminal or review its changes. The lower part shows what they used.
class AgentPanel final : public QWidget {
    Q_OBJECT

public:
    /// 這個視窗的終端機：程序編號 → 名稱。只有在這裡面的代理才能操控
    /// This window's terminals: the number of the process and the name. Only agents inside them can be controlled.
    using Terminals = std::function<QHash<qint64, QString>()>;
    /// 多久找一次執行中的代理；只在看得到時 / How often it looks for running agents, only while it can be seen.
    static constexpr int kScanMs = 5000;

    AgentPanel(AgentMonitor* monitor, AgentLimitWatch* limits, Terminals terminals, const QString& configFolder, QWidget* parent = nullptr);

    void setProject(const QString& root);

signals:
    void startRequested();
    void worktreesRequested();
    void showRequested(const je::AgentSession& agent);
    void interruptRequested(const je::AgentSession& agent);
    void reviewRequested(const je::AgentSession& agent);
    void sendRequested(const je::AgentSession& agent, const QString& text);
    void claudeLimitsRequested();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QToolButton* addButton(const QString& text, IconId icon, const char* name);
    QWidget* createAgents();
    void connectAgents();
    void scan();
    void take(const QList<ListedAgent>& agents);
    void showAgents();
    void showRow(int row, const ListedAgent& agent);
    void showTotal();
    void updateButtons();
    void send();
    const AgentSession* current() const;

    AgentMonitor* monitor_;
    AgentLimitWatch* limits_;
    Terminals terminals_;
    QString project_;
    /// 只有工作執行緒會用 / Used by the worker only.
    std::shared_ptr<AgentScanner> scanner_;
    QTimer* timer_;
    bool scanning_ = false;
    bool again_ = false;
    bool scanned_ = false;
    /// 這個專案的在前 / Those of this project come first.
    QList<ListedAgent> agents_;
    QLabel* total_;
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
