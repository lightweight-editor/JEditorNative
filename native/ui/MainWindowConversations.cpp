// MainWindow 的代理對話：接續以前的對話，以及記住關閉專案時還在執行的代理。
// The conversations part of MainWindow: going on with an earlier conversation, and remembering the agents that still ran when a project closed.

#include "ui/MainWindow.h"

#include "core/AgentConversations.h"
#include "core/AgentLaunch.h"
#include "core/AgentLoad.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"
#include "ui/AgentWatch.h"
#include "ui/NotificationCenter.h"
#include "ui/TerminalPanel.h"

#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSettings>
#include <QStatusBar>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kStatusMs = 8000;
constexpr char kNotificationGroup[] = "Agents";
constexpr char kInterruptedKey[] = "interruptedAgents";
constexpr char kRestingKey[] = "restingAgents";

QString agentsKey(const QString& root, const char* key) {
    return projectGroup(root) + u'/' + QLatin1StringView(key);
}

QString idOf(const QString& agent, const QString& conversation) {
    return agent + u'/' + conversation;
}

void saveAgents(QSettings& settings, const QString& key, const QJsonArray& agents) {
    if (agents.isEmpty()) {
        settings.remove(key);
    } else {
        settings.setValue(key, QJsonDocument(agents).toJson(QJsonDocument::Compact));
    }
}

QJsonArray savedAgents(const QSettings& settings, const QString& key) {
    return QJsonDocument::fromJson(settings.value(key).toByteArray()).array();
}

QThreadPool* conversationPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

QList<PastConversation> resumable(const QSet<QString>& wanted) {
    const std::atomic_bool cancelled = false;
    QList<PastConversation> all = ConversationReader(UsageFolders::ofThisComputer()).read({}, cancelled);
    all.removeIf([&wanted](const PastConversation& each) { return !wanted.contains(idOf(each.agent, each.conversation)) || resumeCommand(each.agent, each.resumeId).isEmpty(); });
    return all;
}

}  // namespace

void MainWindow::saveInterruptedAgents(QSettings& settings) const {
    QJsonArray interrupted;
    const QList<ListedAgent> here = agentWatch_->agentsHere();
    for (const ListedAgent& agent : here) {
        // 標題可能透露內容，所以不寫下來，下次再查 / The title may tell what it is about, so it is not written down but looked up next time.
        interrupted.append(QJsonObject{{"agent", agent.session.agent}, {"conversation", agent.conversation}});
    }
    saveAgents(settings, agentsKey(projectRoot_, kInterruptedKey), interrupted);
}

void MainWindow::findConversations(const QJsonArray& wanted, std::function<void(const QList<PastConversation>&)> found) {
    QSet<QString> ids;
    for (const QJsonValue& each : wanted) {
        ids.insert(idOf(each["agent"].toString(), each["conversation"].toString()));
    }
    if (ids.isEmpty()) {
        found({});
        return;
    }
    auto* watcher = new QFutureWatcher<QList<PastConversation>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, found = std::move(found), root = projectRoot_] {
        watcher->deleteLater();
        if (root == projectRoot_) {
            found(watcher->result());
        }
    });
    watcher->setFuture(QtConcurrent::run(conversationPool(), [ids] { return resumable(ids); }));
}

void MainWindow::offerInterruptedAgents() {
    const std::unique_ptr<QSettings> settings = openSettings();
    findConversations(savedAgents(*settings, agentsKey(projectRoot_, kRestingKey)), [this](const QList<PastConversation>& found) {
        QList<PastConversation> resting = found;
        // 找的時候又休息了的也留著 / Those that went to rest while this was looking stay as well.
        for (const PastConversation& each : agentWatch_->resting()) {
            resting.prepend(each);
        }
        if (!resting.isEmpty()) {
            agentWatch_->setResting(resting);
        }
    });
    const QString key = agentsKey(projectRoot_, kInterruptedKey);
    const QJsonArray interrupted = savedAgents(*settings, key);
    // 只問一次；之後在「對話」清單裡仍然找得到 / Asked only once. They can still be found in the list of conversations.
    settings->remove(key);
    findConversations(interrupted, [this](const QList<PastConversation>& found) {
        if (found.isEmpty()) {
            return;
        }
        QStringList names;
        for (const PastConversation& each : found) {
            names.append(each.title.isEmpty() ? each.agent : tr("%1: %2").arg(each.agent, each.title));
        }
        const auto resumeAll = [this, found, root = projectRoot_] {
            for (const PastConversation& each : root == projectRoot_ ? found : QList<PastConversation>()) {
                resumeConversation(each);
            }
        };
        NotificationCenter::post(this, {.group = QLatin1StringView(kNotificationGroup),
                                        .title = tr("Agents were still running when this project closed"),
                                        .content = names.join(u'\n'),
                                        .actions = {{tr("Continue Their Conversations"), resumeAll}},
                                        .sticky = true});
    });
}

void MainWindow::saveRestingAgents() const {
    QJsonArray resting;
    for (const PastConversation& each : agentWatch_->resting()) {
        resting.append(QJsonObject{{"agent", each.agent}, {"conversation", each.conversation}});
    }
    saveAgents(*openSettings(), agentsKey(projectRoot_, kRestingKey), resting);
}

void MainWindow::restAgent(const ListedAgent& agent) {
    struct Found {
        QStringList programs;
        QList<PastConversation> conversations;
    };
    const QString& name = agent.session.agent;
    const qint64 terminal = terminal_->processes().key(agent.session.terminal, 0);
    auto* watcher = new QFutureWatcher<Found>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, agent, name, root = projectRoot_] {
        watcher->deleteLater();
        const Found found = watcher->result();
        // 查的時候可能又交代了事情 / It may have been told to do something in the meantime.
        const QList<ListedAgent>& all = agentWatch_->agents();
        const auto now = std::find_if(all.cbegin(), all.cend(), [&agent](const ListedAgent& each) { return each.pid == agent.pid; });
        if (root != projectRoot_ || now == all.cend() || !agentWatch_->isHere(now->session)) {
            return;
        }
        if (now->session.phase != AgentSession::Phase::Done) {
            statusBar()->showMessage(tr("%1 is working again, so it was left running").arg(name), kStatusMs);
            return;
        }
        if (!found.programs.isEmpty()) {
            NotificationCenter::post(this, {.group = QLatin1StringView(kNotificationGroup),
                                            .type = NotificationType::Warning,
                                            .title = tr("%1 cannot rest, because these programs would end with it").arg(name),
                                            .content = found.programs.join(u'\n')});
            return;
        }
        if (found.conversations.isEmpty()) {
            statusBar()->showMessage(tr("The conversation with %1 has no record to continue from, so it was left running").arg(name), kStatusMs);
            return;
        }
        terminal_->closeTerminalNamed(agent.session.terminal);
        agentWatch_->addResting(found.conversations.constFirst(), agent.pid);
        agentWatch_->scan();
        statusBar()->showMessage(tr("%1 is resting. Select it in the list of agents to continue.").arg(name), kStatusMs);
    });
    watcher->setFuture(QtConcurrent::run(conversationPool(), [pid = agent.pid, terminal, id = idOf(name, agent.conversation)] {
        return Found{programsBesideAgent(pid, terminal), resumable({id})};
    }));
}

void MainWindow::resumeConversation(const PastConversation& conversation) {
    const QList<ListedAgent>& running = agentWatch_->agents();
    const auto isThis = [&conversation](const QString& agent, const QString& id) { return agent == conversation.agent && id == conversation.conversation; };
    // 剛結束的可能還沒掃描到；真的又在執行的不會留在休息中 / One that just ended may not have been noticed yet, and one that really runs again does not stay
    // among those that rest.
    const QList<PastConversation>& resting = agentWatch_->resting();
    const bool rests = std::any_of(resting.cbegin(), resting.cend(), [&isThis](const PastConversation& each) { return isThis(each.agent, each.conversation); });
    if (!rests && std::any_of(running.cbegin(), running.cend(), [&isThis](const ListedAgent& agent) { return isThis(agent.session.agent, agent.conversation); })) {
        statusBar()->showMessage(tr("This conversation with %1 is running already").arg(conversation.agent), kStatusMs);
        return;
    }
    const QString command = resumeCommand(conversation.agent, conversation.resumeId);
    if (!conversation.folder.isEmpty() && !QFileInfo(conversation.folder).isDir()) {
        statusBar()->showMessage(tr("The folder of this conversation is gone: %1").arg(conversation.folder), kStatusMs);
        return;
    }
    if (!command.isEmpty()) {
        startAgent({.command = command, .folder = conversation.folder, .name = conversation.agent});
    }
}

}  // namespace je
