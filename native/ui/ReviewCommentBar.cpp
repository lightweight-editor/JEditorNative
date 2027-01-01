#include "ui/ReviewCommentBar.h"

#include "core/LspTypes.h"
#include "ui/Icons.h"
#include "ui/Theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTextCursor>
#include <QVBoxLayout>

#include <algorithm>
#include <tuple>
#include <utility>

namespace je {

namespace {

constexpr int kEditLines = 4;
constexpr int kListLines = 5;

void setLines(QWidget* widget, int lines) {
    widget->setMaximumHeight(widget->fontMetrics().lineSpacing() * lines + widget->fontMetrics().height());
}

}  // namespace

ReviewCommentBar::ReviewCommentBar(ReviewCommentStore* store, QWidget* parent)
    : QWidget(parent), store_(store), composer_(new QWidget(this)), place_(new QLabel(composer_)), edit_(new QPlainTextEdit(composer_)),
      filter_(new QCheckBox(this)), listArea_(new QWidget(this)), list_(new QListWidget(listArea_)), reopen_(new QPushButton(tr("Not Done"), listArea_)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(createStorageNotice());
    layout->addWidget(composer_);
    layout->addWidget(filter_);
    layout->addWidget(listArea_);
    filter_->setObjectName(QStringLiteral("handoffCommentsOnly"));
    filter_->hide();
    filter_->installEventFilter(this);
    connect(filter_, &QCheckBox::toggled, this, [this] {
        refill();
        emit filterChanged();
    });

    auto* composing = new QVBoxLayout(composer_);
    composing->setContentsMargins(0, 0, 0, 0);
    place_->setTextFormat(Qt::PlainText);
    place_->setWordWrap(true);
    composing->addWidget(place_);
    edit_->setObjectName(QStringLiteral("reviewCommentEdit"));
    edit_->setAccessibleName(tr("Comment"));
    edit_->setTabChangesFocus(true);
    setLines(edit_, kEditLines);
    edit_->installEventFilter(this);
    composing->addWidget(edit_);
    auto* buttons = new QHBoxLayout;
    auto* add = new QPushButton(tr("Add Comment"), composer_);
    add->setToolTip(QKeySequence(Qt::CTRL | Qt::Key_Return).toString(QKeySequence::NativeText));
    connect(add, &QPushButton::clicked, this, &ReviewCommentBar::save);
    auto* cancel = new QPushButton(tr("Cancel"), composer_);
    connect(cancel, &QPushButton::clicked, this, &ReviewCommentBar::endComposing);
    buttons->addStretch(1);
    buttons->addWidget(add);
    buttons->addWidget(cancel);
    composing->addLayout(buttons);
    composer_->hide();
    createList();
}

QWidget* ReviewCommentBar::createStorageNotice() {
    auto* notice = new QWidget(this);
    auto* layout = new QHBoxLayout(notice);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* status = new QLabel(notice);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    auto* path = new QPushButton(tr("Copy Path"), notice);
    path->setObjectName(QStringLiteral("reviewCommentsCopyPath"));
    connect(path, &QPushButton::clicked, this, [this] {
        if (!store_->storagePath().isEmpty()) {
            QApplication::clipboard()->setText(QDir::toNativeSeparators(store_->storagePath()));
        }
    });
    auto* copy = new QPushButton(tr("Copy Local JSON"), notice);
    copy->setObjectName(QStringLiteral("reviewCommentsCopyLocal"));
    copy->setToolTip(tr("Copy all local review comments, replies and code excerpts to the clipboard."));
    auto* retry = new QPushButton(tr("Retry"), notice);
    retry->setObjectName(QStringLiteral("reviewCommentsRetry"));
    layout->addWidget(status, 1);
    layout->addWidget(path);
    layout->addWidget(copy);
    layout->addWidget(retry);
    connect(retry, &QPushButton::clicked, store_, &ReviewCommentStore::retry);
    connect(copy, &QPushButton::clicked, this, [this] {
        if (!store_->busy() && !store_->localCopy().isEmpty()) {
            QApplication::clipboard()->setText(QString::fromUtf8(store_->localCopy()));
            emit message(tr("Local review comments copied as JSON."));
        }
    });
    const auto updateNotice = [this, notice, status, path, copy, retry] {
        path->setVisible(!store_->storagePath().isEmpty());
        path->setToolTip(QDir::toNativeSeparators(store_->storagePath()));
        status->setText(store_->storageError());
        notice->setVisible(!status->text().isEmpty());
        copy->setVisible(!store_->localCopy().isEmpty());
        copy->setEnabled(!store_->busy());
        retry->setEnabled(!store_->busy());
    };
    connect(store_, &ReviewCommentStore::storageChanged, this, updateNotice);
    updateNotice();
    return notice;
}

void ReviewCommentBar::createList() {
    auto* listing = new QHBoxLayout(listArea_);
    listing->setContentsMargins(0, 0, 0, 0);
    list_->setObjectName(QStringLiteral("reviewComments"));
    list_->setAccessibleName(tr("Review comments"));
    list_->setTextElideMode(Qt::ElideRight);
    list_->installEventFilter(this);
    setLines(list_, kListLines);
    listing->addWidget(list_, 1);
    auto* side = new QVBoxLayout;
    auto* draft = new QPushButton(tr("Add to Handoff Draft"), listArea_);
    draft->setObjectName(QStringLiteral("draftReviewComments"));
    draft->setToolTip(tr("Check the open comments you want to add."));
    connect(draft, &QPushButton::clicked, this, [this, draft] {
        const QList<int> ids = checkedIds();
        if (ids.isEmpty()) {
            emit message(draft->toolTip());
        } else {
            emit draftRequested(ids);
        }
    });
    auto* send = new QPushButton(icon(IconId::Terminal), tr("Send to Terminal"), listArea_);
    auto* workflow = new QPushButton(tr("Use workflow…"), listArea_);
    workflow->setObjectName(QStringLiteral("workflowReviewComments"));
    connect(workflow, &QPushButton::clicked, this, [this] { emit workflowRequested(checkedIds()); });
    connect(send, &QPushButton::clicked, this, &ReviewCommentBar::sendOpen);
    auto* copy = new QPushButton(icon(IconId::Copy), tr("Copy Comments"), listArea_);
    connect(copy, &QPushButton::clicked, this, &ReviewCommentBar::copyOpen);
    connect(reopen_, &QPushButton::clicked, this, [this] { store_->setHandled(currentId(), false); });
    for (QPushButton* button : {draft, workflow, send, copy, reopen_}) {
        side->addWidget(button);
    }
    side->addStretch(1);
    listing->addLayout(side);
    connect(list_, &QListWidget::itemActivated, this, [this] { emit activated(currentId()); });
    connect(list_, &QListWidget::itemPressed, this, [this](QListWidgetItem* item) { checkedOnPress_ = item->checkState() == Qt::Checked; });
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const bool checkStateChanged = checkedOnPress_ != (item->checkState() == Qt::Checked);
        if (!checkStateChanged) {
            emit activated(currentId());
        }
    });
    connect(list_, &QListWidget::currentRowChanged, this, [this] {
        const ReviewComment* comment = store_->find(currentId());
        reopen_->setEnabled(comment != nullptr && comment->handled);
    });
    auto* erase = new QShortcut(QKeySequence(Qt::Key_Delete), list_);
    erase->setContext(Qt::WidgetShortcut);
    connect(erase, &QShortcut::activated, this, [this] { store_->remove(currentId()); });
    connect(store_, &ReviewCommentStore::changed, this, &ReviewCommentBar::refill);
    refill();
}

bool ReviewCommentBar::isComposing() const {
    return composer_->isVisibleTo(this);
}

bool ReviewCommentBar::listHasFocus() const {
    return list_->hasFocus();
}

int ReviewCommentBar::currentId() const {
    const QListWidgetItem* item = list_->currentItem();
    return item != nullptr ? item->data(Qt::UserRole).toInt() : 0;
}

void ReviewCommentBar::setProject(const QString& folder) {
    const QString key = pathKey(folder);
    if (key == project_) {
        return;
    }
    if (!project_.isEmpty() && !composer_->isHidden() && !edit_->document()->isEmpty()) {
        const QTextCursor cursor = edit_->textCursor();
        draft_.text = edit_->toPlainText();
        drafts_.insert(project_, SavedDraft{draft_, cursor.anchor(), cursor.position()});
    }
    // 換專案也要清掉輸入框的復原紀錄 / Undo in another project must never bring back the previous text.
    composer_->hide();
    edit_->clear();
    place_->clear();
    project_ = key;
    const SavedDraft saved = drafts_.take(project_);
    draft_ = saved.comment;
    if (draft_.path.isEmpty()) {
        return;
    }
    // 回來時磁碟可能又有更新，位置仍屬於原來那份差異 / The files can change while away. Keep the original tree and lines.
    place_->setText(tr("Restored draft on %1 (original version)").arg(commentPlace(draft_)));
    edit_->setPlainText(draft_.text);
    QTextCursor cursor = edit_->textCursor();
    cursor.setPosition(saved.anchor);
    cursor.setPosition(saved.position, QTextCursor::KeepAnchor);
    edit_->setTextCursor(cursor);
    composer_->show();
}

void ReviewCommentBar::compose(const ReviewComment& draft) {
    // 寫到一半時換了位置，留住已經寫的字 / Moving elsewhere while writing keeps what was typed.
    draft_ = draft;
    place_->setText(tr("Comment on %1").arg(commentPlace(draft)));
    composer_->show();
    edit_->setFocus();
}

void ReviewCommentBar::endComposing() {
    draft_ = {};
    place_->clear();
    edit_->clear();
    composer_->hide();
    emit composingEnded();
}

void ReviewCommentBar::save() {
    if (composer_->isHidden()) {
        return;
    }
    store_->whenLoaded(this, [this] {
        if (composer_->isHidden()) {
            return;
        }
        draft_.text = edit_->toPlainText().trimmed();
        draft_.written = QDateTime::currentDateTimeUtc();
        if (draft_.text.isEmpty() || store_->add(draft_)) {
            endComposing();
        }
    });
}

bool ReviewCommentBar::eventFilter(QObject* watched, QEvent* event) {
    if ((watched == list_ || watched == filter_) && event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Space) {
        event->accept();
        return true;
    }
    if (watched != edit_ || (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress)) {
        return QWidget::eventFilter(watched, event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
    const bool saves = enter && key->modifiers().testFlag(Qt::ControlModifier);
    if (!saves && key->key() != Qt::Key_Escape) {
        return QWidget::eventFilter(watched, event);
    }
    // 先攔下主視窗同樣的快捷鍵 / Take the key before the main window's shortcuts do.
    event->accept();
    if (event->type() == QEvent::KeyPress) {
        saves ? save() : endComposing();
    }
    return true;
}

void ReviewCommentBar::setHandoff(int number, const QList<int>& ids) {
    if (handoff_ == number && handoffIds_ == QSet<int>(ids.cbegin(), ids.cend())) {
        return;
    }
    const QSignalBlocker quiet(filter_);
    handoff_ = number;
    handoffIds_ = QSet<int>(ids.cbegin(), ids.cend());
    filter_->setChecked(number > 0);
    filter_->setVisible(number > 0);
    list_->clear();
    refill();
}

void ReviewCommentBar::setReconsider(const QHash<int, int>& lines) {
    if (reconsider_ != lines) {
        reconsider_ = lines;
        refill();
    }
}

bool ReviewCommentBar::includes(int id) const {
    return !filter_->isChecked() || handoffIds_.contains(id);
}

QList<int> ReviewCommentBar::checkedIds() const {
    QList<int> ids;
    for (int row = 0; row < list_->count(); ++row) {
        const QListWidgetItem* item = list_->item(row);
        if (item->checkState() == Qt::Checked) {
            ids.append(item->data(Qt::UserRole).toInt());
        }
    }
    return ids;
}

void ReviewCommentBar::refill() {
    const int current = currentId();
    const QList<int> checked = checkedIds();
    const QSet<int> selected(checked.cbegin(), checked.cend());
    list_->clear();
    QList<ReviewComment> comments = store_->comments();
    if (handoff_) {
        const auto available = std::count_if(comments.cbegin(), comments.cend(), [this](const ReviewComment& comment) { return handoffIds_.contains(comment.id); });
        filter_->setText(tr("Only show comments from handoff #%1 (%2 of %3 available)").arg(handoff_).arg(available).arg(handoffIds_.size()));
        comments.removeIf([this](const ReviewComment& comment) { return !includes(comment.id); });
    }
    std::stable_sort(comments.begin(), comments.end(), [](const ReviewComment& a, const ReviewComment& b) {
        return std::tie(a.handled, a.path, a.line) < std::tie(b.handled, b.path, b.line);
    });
    for (const ReviewComment& comment : std::as_const(comments)) {
        const QString text = comment.text.simplified();
        auto* item = new QListWidgetItem(QStringLiteral("%1 %2  %3").arg(comment.handled ? QChar(0x2713) : QChar(0x2003)).arg(commentPlace(comment))
                                             .arg(comment.handled && !comment.note.isEmpty() ? text + QStringLiteral("  →  ") + comment.note.simplified() : text), list_);
        item->setData(Qt::UserRole, comment.id);
        item->setToolTip(Qt::convertFromPlainText(comment.handled ? comment.text + QStringLiteral("\n\n→ ") + comment.note : comment.text));
        if (comment.handled) {
            if (reconsider_.contains(comment.id)) {
                const QString reason = reconsider_.value(comment.id) ? tr("Recheck") : tr("Locate manually");
                item->setText(reason + QStringLiteral(" · ") + item->text());
            } else {
                item->setForeground(currentTheme().mutedForeground);
            }
            item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
        } else {
            item->setCheckState(selected.contains(comment.id) ? Qt::Checked : Qt::Unchecked);
        }
        if (comment.id == current) {
            list_->setCurrentItem(item);
        }
    }
    const ReviewComment* selectedComment = store_->find(currentId());
    reopen_->setEnabled(selectedComment != nullptr && selectedComment->handled);
    listArea_->setVisible(list_->count() > 0);
}

QList<ReviewComment> ReviewCommentBar::openComments() const {
    QList<ReviewComment> open;
    for (const ReviewComment& comment : store_->comments()) {
        if (!comment.handled && includes(comment.id)) {
            open.append(comment);
        }
    }
    return open;
}

void ReviewCommentBar::copyOpen() {
    const auto open = openComments();
    if (!open.isEmpty()) {
        QApplication::clipboard()->setText(reviewCommentsText(open));
    }
    emit message(open.isEmpty() ? tr("There are no open comments.") : tr("%n comment(s) copied.", nullptr, static_cast<int>(open.size())));
}

void ReviewCommentBar::sendOpen() {
    const auto open = openComments();
    if (open.isEmpty()) {
        emit message(tr("There are no open comments."));
    } else {
        emit sendRequested(reviewCommentsText(open));
    }
}

}  // namespace je
