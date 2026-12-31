#include "ui/PullRequestFeedbackViews.h"

#include "ui/Icons.h"
#include "ui/ItemViewKeys.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QDesktopServices>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTextBlock>
#include <QTextCursor>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kIndexRole = Qt::UserRole + 1;
constexpr int kListStretch = 2;
constexpr int kTextStretch = 3;
// 方向鍵快速掃過清單時，只讀停下來的那一個 / Arrowing quickly through the list reads only the one it stops on.
constexpr int kSelectDelayMs = 250;
constexpr int kMaxSummaryChars = 200;

QString outcomeText(CheckOutcome outcome) {
    switch (outcome) {
    case CheckOutcome::Passed: return PullRequestChecksView::tr("Passed");
    case CheckOutcome::Failed: return PullRequestChecksView::tr("Failed");
    case CheckOutcome::Skipped: return PullRequestChecksView::tr("Skipped");
    case CheckOutcome::Pending: break;
    }
    return PullRequestChecksView::tr("Pending");
}

QPlainTextEdit* textView(QWidget* parent, const char* name, const QString& accessibleName) {
    auto* view = new QPlainTextEdit(parent);
    view->setObjectName(QLatin1String(name));
    view->setAccessibleName(accessibleName);
    view->setReadOnly(true);
    view->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    return view;
}

QLabel* noteLabel(QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->hide();
    return label;
}

/// 清單在上、文字在下，按鈕在最下面 / The list above, the text below, and the buttons at the bottom.
void arrange(QWidget* host, QTreeWidget* list, QLabel* note, QPlainTextEdit* text, const QList<QPushButton*>& buttons) {
    auto* layout = new QVBoxLayout(host);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(toolBarSpacing());
    auto* splitter = new QSplitter(Qt::Vertical, host);
    splitter->addWidget(list);
    auto* below = new QWidget(splitter);
    auto* lower = new QVBoxLayout(below);
    lower->setContentsMargins(0, 0, 0, 0);
    lower->setSpacing(toolBarSpacing());
    lower->addWidget(note);
    lower->addWidget(text, 1);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    for (QPushButton* button : buttons) {
        row->addWidget(button);
    }
    lower->addLayout(row);
    splitter->addWidget(below);
    splitter->setStretchFactor(0, kListStretch);
    splitter->setStretchFactor(1, kTextStretch);
    splitter->setChildrenCollapsible(false);
    layout->addWidget(splitter);
}

void setNote(QLabel* label, const QString& text) {
    label->setText(text);
    label->setVisible(!text.isEmpty());
}

}  // namespace

QTreeWidget* pullRequestTree(QWidget* parent, const QStringList& headers, const char* name) {
    auto* view = new QTreeWidget(parent);
    view->setObjectName(QLatin1String(name));
    view->setHeaderLabels(headers);
    view->setRootIsDecorated(false);
    view->setUniformRowHeights(true);
    view->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    view->header()->setStretchLastSection(true);
    new ReturnActivatesItem(view);
    return view;
}

void openWebLink(const QUrl& url) {
    if (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http")) {
        QDesktopServices::openUrl(url);
    }
}

PullRequestChecksView::PullRequestChecksView(QWidget* parent)
    : QWidget(parent), list_(pullRequestTree(this, {tr("Check"), tr("Status")}, "pullRequestChecks")), note_(noteLabel(this)),
      log_(textView(this, "pullRequestLog", tr("Log of the failed check"))), open_(new QPushButton(icon(IconId::External), tr("Open in Browser"), this)),
      send_(new QPushButton(icon(IconId::Agent), tr("Send to Agent"), this)), timer_(new QTimer(this)) {
    note_->setObjectName(QStringLiteral("pullRequestLogNote"));
    open_->setObjectName(QStringLiteral("openCheck"));
    send_->setObjectName(QStringLiteral("sendCheck"));
    send_->setToolTip(tr("Sends the selected part of the log, or the errors and the end of it"));
    log_->setLineWrapMode(QPlainTextEdit::NoWrap);
    arrange(this, list_, note_, log_, {open_, send_});
    timer_->setSingleShot(true);
    timer_->setInterval(kSelectDelayMs);
    connect(timer_, &QTimer::timeout, this, [this] {
        const PullRequestCheck* check = current();
        if (check != nullptr && check->outcome == CheckOutcome::Failed && check->job > 0 && check->job != asked_ && isVisible()) {
            asked_ = check->job;
            const PullRequestCheck wanted = *check;
            showNote(tr("Loading the log…"));
            emit logWanted(wanted);
        }
    });
    connect(list_, &QTreeWidget::currentItemChanged, this, &PullRequestChecksView::checkChanged);
    connect(list_, &QTreeWidget::itemActivated, this, [this] { open_->click(); });
    connect(open_, &QPushButton::clicked, this, [this] {
        if (const PullRequestCheck* check = current()) {
            openWebLink(QUrl(check->link));
        }
    });
    connect(send_, &QPushButton::clicked, this, &PullRequestChecksView::send);
    checkChanged();
}

const PullRequestCheck* PullRequestChecksView::current() const {
    const QTreeWidgetItem* item = list_->currentItem();
    const int index = item != nullptr ? item->data(0, kIndexRole).toInt() : -1;
    return index >= 0 && index < checks_.size() ? &checks_.at(index) : nullptr;
}

void PullRequestChecksView::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    timer_->start();
}

void PullRequestChecksView::setChecks(const QList<PullRequestCheck>& checks) {
    checks_ = checks;
    asked_ = 0;
    {
        const QSignalBlocker quiet(list_);
        list_->clear();
        QTreeWidgetItem* failed = nullptr;
        for (int i = 0; i < checks.size(); ++i) {
            const PullRequestCheck& check = checks.at(i);
            auto* item = new QTreeWidgetItem(list_, {textFromOthers(check.name).simplified(), outcomeText(check.outcome)});
            item->setData(0, kIndexRole, i);
            item->setToolTip(0, check.link);
            if (check.outcome == CheckOutcome::Failed) {
                item->setForeground(1, currentTheme().error);
                failed = failed != nullptr ? failed : item;
            }
        }
        list_->setCurrentItem(failed);
    }
    checkChanged();
}

void PullRequestChecksView::checkChanged() {
    const PullRequestCheck* check = current();
    open_->setEnabled(check != nullptr && !check->link.isEmpty());
    if (check != nullptr && check->job > 0 && check->job == loaded_) {
        asked_ = loaded_;
        setNote(note_, {});
        send_->setEnabled(true);
        return;
    }
    loaded_ = 0;
    asked_ = 0;
    log_->clear();
    send_->setEnabled(false);
    if (check == nullptr || check->outcome != CheckOutcome::Failed) {
        setNote(note_, checks_.isEmpty() ? QString() : tr("Select a failed check to see its log."));
    } else if (check->job <= 0) {
        setNote(note_, tr("Another service keeps the log of this check. Open it in the browser."));
    } else {
        setNote(note_, {});
        timer_->start();
    }
}

void PullRequestChecksView::showLog(qint64 job, const QString& log) {
    const PullRequestCheck* check = current();
    if (check == nullptr || check->job != job) {
        return;
    }
    if (log.trimmed().isEmpty()) {
        showNote(tr("The log of this check is empty."));
        return;
    }
    loaded_ = job;
    setNote(note_, {});
    log_->setPlainText(log);
    // 原因就在說失敗的那一行上面 / The cause is right above the line that says it failed.
    log_->setTextCursor(QTextCursor(log_->document()->findBlockByNumber(failureLine(log))));
    log_->centerCursor();
    send_->setEnabled(true);
}

void PullRequestChecksView::showNote(const QString& text) {
    setNote(note_, text);
}

void PullRequestChecksView::send() {
    const PullRequestCheck* check = current();
    if (check == nullptr || check->job != loaded_) {
        return;
    }
    const QString part = log_->textCursor().selectedText().replace(QChar::ParagraphSeparator, u'\n');
    emit sendRequested(check->name, part.trimmed().isEmpty() ? failureExcerpt(log_->toPlainText()) : part);
}

PullRequestThreadsView::PullRequestThreadsView(QWidget* parent)
    : QWidget(parent), list_(pullRequestTree(this, {tr("Place"), tr("Author"), tr("State"), tr("Comment")}, "pullRequestThreads")),
      note_(noteLabel(this)), text_(textView(this, "pullRequestThreadText", tr("The selected comments, as an agent would get them"))),
      review_(new QPushButton(tr("Add to Review"), this)), send_(new QPushButton(icon(IconId::Agent), tr("Send to Agent"), this)) {
    review_->setObjectName(QStringLiteral("reviewThreads"));
    review_->setToolTip(tr("Shows the selected comments at their lines in the review window"));
    send_->setObjectName(QStringLiteral("sendThreads"));
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    arrange(this, list_, note_, text_, {review_, send_});
    connect(list_, &QTreeWidget::itemSelectionChanged, this, &PullRequestThreadsView::selectionChanged);
    connect(list_, &QTreeWidget::itemActivated, this, [this](const QTreeWidgetItem* item) {
        openWebLink(QUrl(threads_.value(item->data(0, kIndexRole).toInt()).url));
    });
    connect(review_, &QPushButton::clicked, this, [this] { emit reviewRequested(selected()); });
    connect(send_, &QPushButton::clicked, this, [this] { emit sendRequested(text_->toPlainText()); });
    selectionChanged();
}

int PullRequestThreadsView::openCount() const {
    return static_cast<int>(std::count_if(threads_.cbegin(), threads_.cend(), [](const ReviewThread& thread) { return !thread.resolved; }));
}

void PullRequestThreadsView::setThreads(const PullRequest& request, const QString& number, const QList<ReviewThread>& threads) {
    request_ = request;
    number_ = number;
    threads_ = threads;
    // 還沒解決的排前面 / Those that are not resolved come first.
    std::stable_partition(threads_.begin(), threads_.end(), [](const ReviewThread& thread) { return !thread.resolved; });
    {
        const QSignalBlocker quiet(list_);
        list_->clear();
        for (int i = 0; i < threads_.size(); ++i) {
            const ReviewThread& thread = threads_.at(i);
            const PullRequestComment first = thread.comments.value(0);
            const QString state = thread.resolved ? tr("Resolved") : thread.outdated ? tr("Code changed since") : tr("Open");
            auto* item = new QTreeWidgetItem(list_, {threadPlace(thread), first.author, state, first.body.simplified().left(kMaxSummaryChars)});
            item->setData(0, kIndexRole, i);
            for (int column = 0; thread.resolved && column < list_->columnCount(); ++column) {
                item->setForeground(column, currentTheme().mutedForeground);
            }
        }
        if (openCount() > 0) {
            list_->setCurrentItem(list_->topLevelItem(0));
        }
    }
    setNote(note_, threads_.isEmpty() && request.number > 0 ? tr("No comments on lines.") : QString());
    selectionChanged();
}

void PullRequestThreadsView::showNote(const QString& text) {
    setNote(note_, text);
}

QList<ReviewThread> PullRequestThreadsView::selected() const {
    QList<ReviewThread> threads;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        if (list_->topLevelItem(i)->isSelected()) {
            threads.append(threads_.at(i));
        }
    }
    return threads;
}

void PullRequestThreadsView::placeOldLines(const QString& diff, const QString& head) {
    if (!je::placeOldLines(threads_, diff, head)) {
        return;
    }
    for (int row = 0; row < list_->topLevelItemCount(); ++row) {
        QTreeWidgetItem* item = list_->topLevelItem(row);
        item->setText(0, threadPlace(threads_.at(item->data(0, kIndexRole).toInt())));
    }
    selectionChanged();
}

void PullRequestThreadsView::selectionChanged() {
    const QList<ReviewThread> threads = selected();
    text_->setPlainText(threads.isEmpty() ? QString() : threadsText(request_, number_, threads));
    review_->setEnabled(!threads.isEmpty());
    send_->setEnabled(!threads.isEmpty());
}

}  // namespace je
