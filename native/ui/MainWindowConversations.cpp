// MainWindow 的代理對話：接續以前的對話，以及記住關閉專案時還在執行的代理。
// The conversations part of MainWindow: going on with an earlier conversation, and remembering the agents that still ran when a project closed.

#include "ui/MainWindow.h"

#include "core/AgentConversations.h"
#include "core/AgentLaunch.h"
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

namespace je {

namespace {

constexpr int kStatusMs = 8000;
constexpr char kNotificationGroup[] = "Agents";
constexpr char kInterruptedKey[] = "interruptedAgents";

QString interruptedKey(const QString& root) {
    return projectGroup(root) + u'/' + QLatin1StringView(kInterruptedKey);
}

}  // namespace

void MainWindow::saveInterruptedAgents(QSettings& settings) const {
    QJsonArray interrupted;
    const QList<ListedAgent> here = agentWatch_->agentsHere();
    for (const ListedAgent& agent : here) {
        // 標題可能透露內容，所以不寫下來，下次再查 / The title may tell what it is about, so it is not written down but looked up next time.
        interrupted.append(QJsonObject{{"agent", agent.session.agent}, {"conversation", agent.conversation}});
    }
    if (interrupted.isEmpty()) {
        settings.remove(interruptedKey(projectRoot_));
    } else {
        settings.setValue(interruptedKey(projectRoot_), QJsonDocument(interrupted).toJson(QJsonDocument::Compact));
    }
}

void MainWindow::offerInterruptedAgents() {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QJsonArray interrupted = QJsonDocument::fromJson(settings->value(interruptedKey(projectRoot_)).toByteArray()).array();
    if (interrupted.isEmpty()) {
        return;
    }
    // 只問一次；之後在「對話」清單裡仍然找得到 / Asked only once. They can still be found in the list of conversations.
    settings->remove(interruptedKey(projectRoot_));
    QSet<QString> wanted;
    for (const QJsonValue& each : interrupted) {
        wanted.insert(each["agent"].toString() + u'/' + each["conversation"].toString());
    }
    auto* watcher = new QFutureWatcher<QList<PastConversation>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root = projectRoot_] {
        watcher->deleteLater();
        const QList<PastConversation> found = watcher->result();
        if (root != projectRoot_ || found.isEmpty()) {
            return;
        }
        QStringList names;
        for (const PastConversation& each : found) {
            names.append(each.title.isEmpty() ? each.agent : tr("%1: %2").arg(each.agent, each.title));
        }
        const auto resumeAll = [this, found, root] {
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
    static QThreadPool* pool = createWorkerPool(1);
    watcher->setFuture(QtConcurrent::run(pool, [wanted] {
        const std::atomic_bool cancelled = false;
        QList<PastConversation> all = ConversationReader(UsageFolders::ofThisComputer()).read({}, cancelled);
        all.removeIf([&wanted](const PastConversation& each) {
            return !wanted.contains(each.agent + u'/' + each.conversation) || resumeCommand(each.agent, each.resumeId).isEmpty();
        });
        return all;
    }));
}

void MainWindow::resumeConversation(const PastConversation& conversation) {
    const QList<ListedAgent>& running = agentWatch_->agents();
    const bool isRunning = std::any_of(running.cbegin(), running.cend(), [&conversation](const ListedAgent& agent) {
        return agent.session.agent == conversation.agent && agent.conversation == conversation.conversation;
    });
    if (isRunning) {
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
