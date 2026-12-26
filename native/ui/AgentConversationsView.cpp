#include "ui/AgentConversationsView.h"

#include "core/WorkerPools.h"
#include "ui/AgentMonitor.h"
#include "ui/AgentUsageView.h"
#include "ui/AgentWatch.h"
#include "ui/IconButton.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QTimeZone>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr int kIdRole = Qt::UserRole;

QThreadPool* readPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

QString idOf(const PastConversation& conversation) {
    return conversation.agent + u'/' + conversation.conversation;
}

bool matches(const PastConversation& conversation, const QStringList& words) {
    return std::all_of(words.cbegin(), words.cend(), [&conversation](const QString& word) {
        return conversation.title.contains(word, Qt::CaseInsensitive) || conversation.agent.contains(word, Qt::CaseInsensitive)
            || conversation.folder.contains(word, Qt::CaseInsensitive);
    });
}

}  // namespace

AgentConversationsView::AgentConversationsView(AgentWatch* watch, AgentUsageView* usage, QWidget* parent)
    : QWidget(parent), watch_(watch), usage_(usage), reader_(std::make_shared<ConversationReader>(UsageFolders::ofThisComputer())),
      filter_(new QLineEdit(this)), scope_(new QComboBox(this)), list_(new QListWidget(this)), note_(new QLabel(this)), go_(new QToolButton(this)) {
    filter_->setObjectName(QStringLiteral("conversationFilter"));
    filter_->setPlaceholderText(tr("Search titles, folders and agents"));
    filter_->setClearButtonEnabled(true);
    scope_->setObjectName(QStringLiteral("conversationScope"));
    scope_->addItems({tr("This project"), tr("All projects")});
    list_->setObjectName(QStringLiteral("conversationList"));
    list_->setTextElideMode(Qt::ElideRight);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    note_->setObjectName(QStringLiteral("conversationNote"));
    note_->setWordWrap(true);
    note_->setAlignment(Qt::AlignTop);
    note_->setContentsMargins(toolBarMargins());
    go_->setObjectName(QStringLiteral("conversationGo"));
    go_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    bar->addWidget(filter_, 1);
    bar->addWidget(scope_);
    auto* bottom = new QHBoxLayout;
    bottom->setContentsMargins(toolBarMargins());
    bottom->addStretch(1);
    bottom->addWidget(go_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(note_, 1);
    layout->addWidget(list_, 1);
    layout->addLayout(bottom);
    connect(filter_, &QLineEdit::textChanged, this, &AgentConversationsView::showRows);
    connect(scope_, &QComboBox::currentIndexChanged, this, &AgentConversationsView::read);
    connect(list_, &QListWidget::currentRowChanged, this, &AgentConversationsView::updateButton);
    connect(list_, &QListWidget::itemActivated, this, &AgentConversationsView::go);
    connect(go_, &QToolButton::clicked, this, &AgentConversationsView::go);
    connect(usage_, &AgentUsageView::updated, this, &AgentConversationsView::showRows);
    connect(watch_, &AgentWatch::scanned, this, &AgentConversationsView::showRows);
    showRows();
}

AgentConversationsView::~AgentConversationsView() {
    cancel();
}

void AgentConversationsView::cancel() {
    if (cancelled_) {
        *cancelled_ = true;
        cancelled_.reset();
    }
}

void AgentConversationsView::setProject(const QString& root) {
    project_ = root;
    all_.clear();
    loaded_ = false;
    showRows();
    read();
}

void AgentConversationsView::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    read();
}

void AgentConversationsView::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    cancel();
}

void AgentConversationsView::read() {
    if (!isVisible()) {
        return;
    }
    cancel();
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<QList<PastConversation>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancelled = cancelled_] {
        watcher->deleteLater();
        if (*cancelled) {
            return;
        }
        cancelled_.reset();
        loaded_ = true;
        all_ = watcher->result();
        showRows();
    });
    const QString root = scope_->currentIndex() == 0 ? project_ : QString();
    watcher->setFuture(QtConcurrent::run(readPool(), [reader = reader_, root, cancelled = cancelled_] { return reader->read(root, *cancelled); }));
}

const ListedAgent* AgentConversationsView::running(const PastConversation& conversation) const {
    const QList<ListedAgent>& agents = watch_->agents();
    const auto found = std::find_if(agents.cbegin(), agents.cend(), [&conversation](const ListedAgent& agent) {
        return agent.conversation == conversation.conversation && agent.session.agent == conversation.agent;
    });
    return found == agents.cend() ? nullptr : &*found;
}

void AgentConversationsView::showRows() {
    if (!isVisible()) {
        return;
    }
    const QListWidgetItem* before = list_->currentItem();
    const QString selected = before != nullptr ? before->data(kIdRole).toString() : QString();
    const QStringList words = filter_->text().split(u' ', Qt::SkipEmptyParts);
    shown_.clear();
    std::copy_if(all_.cbegin(), all_.cend(), std::back_inserter(shown_), [&words](const PastConversation& each) { return matches(each, words); });
    const QSignalBlocker quiet(list_);
    while (list_->count() > shown_.size()) {
        delete list_->takeItem(list_->count() - 1);
    }
    int current = 0;
    for (int row = 0; row < shown_.size(); ++row) {
        const PastConversation& each = shown_.at(row);
        if (row == list_->count()) {
            list_->addItem(new QListWidgetItem);
        }
        const QString folder = QFileInfo(each.folder).fileName();
        QStringList parts{each.agent, folder.isEmpty() ? tr("unknown") : folder, timeAgo(QDateTime::fromMSecsSinceEpoch(each.modified, QTimeZone::UTC))};
        if (const UsageTotal used = usage_->conversation(each.conversation); !used.isEmpty()) {
            parts.append(costText(used));
        }
        if (running(each) != nullptr) {
            parts.append(tr("running"));
        }
        const QString title = each.title.isEmpty() ? tr("No title") : each.title;
        QListWidgetItem* item = list_->item(row);
        item->setText(title + u'\n' + parts.join(QStringLiteral(" · ")));
        item->setData(kIdRole, idOf(each));
        item->setToolTip(Qt::convertFromPlainText(title + u'\n' + QDir::toNativeSeparators(each.folder)));
        current = idOf(each) == selected ? row : current;
    }
    list_->setCurrentRow(shown_.isEmpty() ? -1 : current);
    list_->setVisible(!shown_.isEmpty());
    note_->setVisible(shown_.isEmpty());
    note_->setText(!loaded_ ? tr("Reading…") : words.isEmpty() ? tr("No earlier conversations here.") : tr("Nothing found."));
    updateButton();
}

const PastConversation* AgentConversationsView::current() const {
    const int row = list_->currentRow();
    return row >= 0 && row < shown_.size() ? &shown_.at(row) : nullptr;
}

void AgentConversationsView::updateButton() {
    const PastConversation* chosen = current();
    const ListedAgent* agent = chosen != nullptr ? running(*chosen) : nullptr;
    const bool isElsewhere = agent != nullptr && !watch_->isHere(agent->session);
    const bool canResume = chosen != nullptr && !resumeCommand(chosen->agent, chosen->resumeId).isEmpty();
    go_->setText(agent != nullptr && !isElsewhere ? tr("Go to Its Terminal") : tr("Continue Here"));
    go_->setEnabled(chosen != nullptr && !isElsewhere && (agent != nullptr || canResume));
    // 兩邊同時接續，紀錄會混在一起 / Going on in two places at once would mix up its record.
    go_->setToolTip(isElsewhere                     ? tr("It still runs in another terminal. End it there first.")
                    : chosen != nullptr && !canResume ? tr("%1 cannot go on with this conversation.").arg(chosen->agent)
                                                      : QString());
}

void AgentConversationsView::go() {
    const PastConversation* chosen = current();
    if (chosen == nullptr || !go_->isEnabled()) {
        return;
    }
    if (const ListedAgent* agent = running(*chosen)) {
        emit showRequested(AgentSession(agent->session));
        return;
    }
    emit resumeRequested(PastConversation(*chosen));
}

}  // namespace je
