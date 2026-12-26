#pragma once

#include "core/AgentConversations.h"
#include "core/RunningAgents.h"

#include <QList>
#include <QString>
#include <QWidget>

#include <atomic>
#include <memory>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QToolButton;

namespace je {

class AgentUsageView;
class AgentWatch;

/// 以前和代理的對話：找出一段，在這個視窗的終端機裡接續。看得到時才讀。
/// Earlier conversations with agents, to find one and go on with it in this window's terminals. It reads only while it can be seen.
class AgentConversationsView final : public QWidget {
    Q_OBJECT

public:
    AgentConversationsView(AgentWatch* watch, AgentUsageView* usage, QWidget* parent = nullptr);
    ~AgentConversationsView() override;

    void setProject(const QString& root);

signals:
    void resumeRequested(const je::PastConversation& conversation);
    /// 還在這個視窗裡執行，去它的終端機就好 / It still runs in this window, so going to its terminal is enough.
    void showRequested(const je::AgentSession& agent);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void read();
    void cancel();
    void showRows();
    void updateButton();
    void go();
    const PastConversation* current() const;
    /// 正在執行的同一段對話 / The same conversation, if it is running.
    const ListedAgent* running(const PastConversation& conversation) const;

    AgentWatch* watch_;
    AgentUsageView* usage_;
    QString project_;
    /// 只有工作執行緒會用 / Used by the worker only.
    std::shared_ptr<ConversationReader> reader_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    QList<PastConversation> all_;
    /// 清單上看得到的 / Those that the list shows.
    QList<PastConversation> shown_;
    bool loaded_ = false;
    QLineEdit* filter_;
    QComboBox* scope_;
    QListWidget* list_;
    QLabel* note_;
    QToolButton* go_;
};

}  // namespace je
