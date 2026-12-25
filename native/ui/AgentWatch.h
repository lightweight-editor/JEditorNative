#pragma once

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

signals:
    void scanned();

private:
    bool hasAgentHere() const;

    AgentMonitor* monitor_;
    Terminals terminals_;
    QString project_;
    /// 只有工作執行緒會用 / Used by the worker only.
    std::shared_ptr<AgentScanner> scanner_;
    QTimer* timer_;
    QList<ListedAgent> agents_;
    bool watched_ = false;
    bool scanning_ = false;
    bool again_ = false;
    bool looked_ = false;
};

}  // namespace je
