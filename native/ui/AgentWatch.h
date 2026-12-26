#pragma once

#include "core/AgentConversations.h"
#include "core/RunningAgents.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>

class QTimer;
class QWidget;

namespace je {

class AgentMonitor;

/// 這台電腦上執行中的代理。有人在看時定時找；沒有人看時，只有這個視窗的終端機裡的代理有動靜才找，關閉專案時才知道哪些還在執行。
/// The agents that run on this computer. While somebody looks it searches regularly. Otherwise only when an agent in this window's terminals
/// did something, so that closing the project knows which ones still run.
class AgentWatch final : public QObject {
    Q_OBJECT

public:
    /// 這個視窗的終端機：程序編號 → 名稱 / This window's terminals: the number of the process and the name.
    using Terminals = std::function<QHash<qint64, QString>()>;
    static constexpr int kScanMs = 5000;

    AgentWatch(AgentMonitor* monitor, Terminals terminals, QWidget* window);

    void setProject(const QString& root);
    void setWatched(bool watched);
    /// 不等下一次 / Without waiting for the next time.
    void scan();

    /// 這個專案的在前 / Those of this project come first.
    const QList<ListedAgent>& agents() const { return agents_; }
    bool hasLooked() const { return looked_; }
    /// 在這個視窗的終端機裡，所以可以操控 / It is in one of this window's terminals and can be controlled.
    bool isHere(const AgentSession& agent) const;
    /// 做完之後看過了 / It was looked at after it was done.
    bool isSeen(const AgentSession& agent) const;
    /// 這個視窗裡還在執行、認得出對話的 / Those that still run in this window and whose conversation is known.
    QList<ListedAgent> agentsHere() const;

    /// 這個專案裡休息中的：結束了，等著接回；又執行起來的會自己離開 / Those of this project that rest: they ended and wait to go on. One that runs again
    /// leaves by itself.
    const QList<PastConversation>& resting() const { return resting_; }
    void setResting(const QList<PastConversation>& conversations);
    /// process 是剛結束的那個，還沒掃描到它結束時不算又在執行 / process is the one that just ended, which does not count as running again before a scan notices.
    void addResting(const PastConversation& conversation, qint64 process);
    void removeResting(const PastConversation& conversation);

signals:
    void scanned();
    void restingChanged();

private:
    bool hasAgentHere() const;
    void dropWoken();

    AgentMonitor* monitor_;
    Terminals terminals_;
    QString project_;
    /// 只有工作執行緒會用 / Used by the worker only.
    std::shared_ptr<AgentScanner> scanner_;
    QTimer* timer_;
    QList<ListedAgent> agents_;
    QList<PastConversation> resting_;
    QHash<QString, qint64> restedProcesses_;
    bool watched_ = false;
    bool scanning_ = false;
    bool again_ = false;
    bool looked_ = false;
};

}  // namespace je
