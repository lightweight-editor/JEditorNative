#pragma once

#include "core/AgentSessions.h"

#include <QHash>
#include <QIcon>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>

class QFileSystemWatcher;

namespace je {

enum class IconTone;

/// 代理狀態的圖示：等你是鈴鐺，做完是打勾，工作中是時鐘 / An agent's icon: a bell when it needs you, a tick when it is done, a clock while
/// it works.
QIcon agentIcon(AgentSession::Phase phase);
IconTone agentTone(AgentSession::Phase phase);
/// 「Claude Code 在等你」這樣的一句話 / A sentence such as "Claude Code needs you".
QString agentText(const AgentSession& agent);
/// 「3 分鐘前」；超過一天顯示日期 / "3 min ago", or the date after a day.
QString timeAgo(const QDateTime& time);

/// 看著設定資料夾裡的代理狀態，挑出在這個專案工作的。代理開始等你或做完時說一聲。
/// Watches the agents' state in the settings folder and picks those that work in this project. It speaks up when one starts to wait
/// for you or has finished.
class AgentMonitor final : public QObject {
    Q_OBJECT

public:
    /// 等這麼久還沒有人回答才通知 / Notify only when nobody has answered for this long.
    static constexpr int kPatienceMs = 5000;
    /// 比這更快做完的，人多半還在旁邊看 / Whoever asked for something quicker than this is most likely still watching.
    static constexpr int kShortTurnMs = 10000;

    AgentMonitor(QString folder, QFileSystemWatcher* watcher, QObject* parent = nullptr);

    void setProject(const QString& root);
    /// 這個專案的代理，需要處理的在前 / This project's agents, the ones that need something first.
    const QList<AgentSession>& agents() const { return agents_; }
    /// 所有專案的 / Those of every project.
    const QList<AgentSession>& everywhere() const { return everywhere_; }
    QString folder() const { return folder_; }
    /// 編輯器的終端機裡需要你的，所有視窗與行程的都算 / Those that need you in the editor's terminals, of every window and process.
    QList<AgentSession> needYou() const;
    /// 讀取請求之後的新狀態，再於介面執行緒執行 / Run on the UI thread after a read started after this request.
    void refreshThen(std::function<void()> action);
    std::optional<AgentSession> projectTurn(const QString& terminal, const QString& turn) const;
    /// 仍是這個專案同一個終端機的同一回合，且沒有在等回答 / Still the same turn and terminal in this project, with no answer pending.
    bool canReceive(const AgentSession& expected) const;
    /// 做完之後看過了 / It was looked at after it was done.
    bool isSeen(const AgentSession& agent) const;
    /// 只記做完的；還在等你的，看過了也還是在等 / Only those that are done count, as one that waits still does after a look.
    void markSeen(const QList<AgentSession>& agents);

    /// 終端機看出來的狀態，寫下來給別的視窗看 / What a terminal can tell, written down for the other windows.
    void report(const AgentSession& agent);
    void forget(const QString& terminal);

    void setDelays(int patienceMs, int shortTurnMs);

signals:
    void changed();
    /// 開始等你，或做完了 / It began to wait for you, or it has finished.
    void attention(const je::AgentSession& agent);

private:
    struct Reading {
        QList<AgentSession> everywhere;
        QList<AgentSession> agents;
        QStringList seen;
    };

    void read();
    void take(const Reading& reading);
    void announceWaiting(const AgentSession& agent);

    QString folder_;
    /// 視窗關閉時可能比這個物件先消失 / May be gone before this object when the window closes.
    QPointer<QFileSystemWatcher> watcher_;
    QString root_;
    QList<AgentSession> agents_;
    QList<AgentSession> everywhere_;
    QStringList seen_;
    /// 每個代理這一輪從什麼時候開始 / When each agent's current turn began.
    QHash<QString, QDateTime> turns_;
    int patienceMs_ = kPatienceMs;
    int shortTurnMs_ = kShortTurnMs;
    bool reading_ = false;
    bool refreshPending_ = false;
    QList<std::function<void()>> afterRead_;
    /// 剛開專案時已經在的狀態不通知 / What was there already when the project opened is not announced.
    bool settled_ = false;
};

}  // namespace je
