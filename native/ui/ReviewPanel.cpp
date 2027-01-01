#include "ui/ReviewPanel.h"

#include "core/ReviewComments.h"
#include "core/Settings.h"
#include "ui/DiffView.h"
#include "ui/Icons.h"
#include "ui/ImageComparison.h"
#include "ui/ImageViewer.h"
#include "ui/ReviewCommentBar.h"
#include "ui/ReviewHintList.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QAbstractButton>
#include <QAbstractListModel>
#include <QComboBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kReloadMs = 3000;
constexpr int kBaseChars = 20;
constexpr int kListWidth = 280;
constexpr int kDiffWidth = 900;
constexpr int kMaxUndo = 20;
constexpr int kMaxListedPoints = 50;
// 快速翻過檔案時不必逐一檢查 / Files that are only passed by need no check.
constexpr int kProblemDelayMs = 400;
// 讓同一畫面更新週期內的連按共用最後一次選擇 / Coalesce key presses within a single display frame.
constexpr int kPreviewDelayMs = 16;
constexpr int kPointRole = Qt::UserRole + 1;
constexpr int kHandoffTimeRole = Qt::UserRole + 2;
constexpr int kMaxTipLines = 12;
constexpr qint64 kMaxImageBytes = 20LL * 1024 * 1024;

QFormLayout* wrappingRow() {
    auto* row = new QFormLayout;
    row->setRowWrapPolicy(QFormLayout::WrapLongRows);
    row->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return row;
}

QString timeText(const QDateTime& time) {
    return QLocale().toString(time.toLocalTime(), QLocale::ShortFormat);
}

/// 圖片的內容改了，可以前後並排看 / An image whose content changed, which can be shown before and after.
bool isChangedImage(const TreeChange& change) {
    return change.binary && !change.isSubmodule() && !change.isLink() && change.oldBlob != change.newBlob && ImageViewer::isImageFile(change.path);
}

}  // namespace

/// 改過的檔案；看完的變淡並打勾 / The changed files; finished ones are faded and ticked.
class ReviewFileModel final : public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;

    void reset(const Review* review) {
        beginResetModel();
        review_ = review;
        endResetModel();
    }

    void seenChanged(SeenRule rule) {
        rule_ = rule;
        if (rowCount({}) > 0) {
            emit dataChanged(index(0), index(rowCount({}) - 1));
        }
    }

    int rowCount(const QModelIndex& parent) const override {
        return parent.isValid() || review_ == nullptr ? 0 : static_cast<int>(review_->files.size());
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || review_ == nullptr || index.row() >= review_->files.size()) {
            return {};
        }
        const ReviewFile& file = review_->files.at(index.row());
        const bool seen = std::all_of(file.hunks.cbegin(), file.hunks.cend(), [this](const ReviewHunk& hunk) { return review_->isSeen(hunk.id, rule_); });
        const Theme& theme = currentTheme();
        switch (role) {
            case Qt::DisplayRole:
                return describe(file, seen);
            case Qt::ToolTipRole:
                return tip(file);
            case Qt::AccessibleDescriptionRole:
                return file.hints.isEmpty() ? QVariant() : tip(file);
            case Qt::ForegroundRole:
                return seen ? theme.mutedForeground : file.change.kind == TreeChange::Kind::Added ? theme.vcsAdded
                       : file.change.kind == TreeChange::Kind::Deleted ? theme.vcsDeleted : theme.vcsModified;
            default:
                return {};
        }
    }

private:
    static QString tip(const ReviewFile& file) {
        QStringList lines{file.change.path == file.change.oldPath ? file.change.path : file.change.oldPath + QStringLiteral(" → ") + file.change.path};
        for (const ReviewHint& hint : file.hints) {
            lines.append(QChar(0x26A0) + QStringLiteral(" ") + hint.text);
        }
        return Qt::convertFromPlainText(lines.mid(0, kMaxTipLines).join(u'\n'));
    }

    static QString describe(const ReviewFile& file, bool seen) {
        const TreeChange& change = file.change;
        const QChar kind = change.kind == TreeChange::Kind::Added ? u'A' : change.kind == TreeChange::Kind::Deleted ? u'D'
                           : change.kind == TreeChange::Kind::Renamed ? u'R' : u'M';
        const QFileInfo info(change.path);
        QString text = QStringLiteral("%1 %2  %3").arg(seen ? QChar(0x2713) : QChar(0x2003)).arg(kind).arg(file.hints.isEmpty() ? info.fileName() : QChar(0x26A0) + QStringLiteral(" ") + info.fileName());
        if (change.added > 0 || change.removed > 0) {
            text += QStringLiteral("  +%1 −%2").arg(change.added).arg(change.removed);
        }
        if (info.path() != QStringLiteral(".")) {
            text += QStringLiteral("  ") + info.path();
        }
        if (file.scope <= 0) {
            text.prepend((file.scope < 0 ? ReviewPanel::tr("Protected") : ReviewPanel::tr("Outside scope")) + QStringLiteral(" · "));
        }
        switch (file.progress) {
            case ReviewProgress::New: return ReviewPanel::tr("New change") + QStringLiteral(" · ") + text;
            case ReviewProgress::Again: return ReviewPanel::tr("Changed again") + QStringLiteral(" · ") + text;
            case ReviewProgress::Restored: return ReviewPanel::tr("Restored") + QStringLiteral(" · ") + text;
            default: return text;
        }
    }

    const Review* review_ = nullptr;
    SeenRule rule_;
};

ReviewPanel::ReviewPanel(CheckpointQueue* queue, ReviewCommentStore* comments, Hooks hooks, QWidget* parent)
    : QWidget(parent), queue_(queue), hooks_(std::move(hooks)), model_(new ReviewFileModel(this)), list_(new QListView(this)),
      bases_(new QComboBox(this)), status_(new QLabel(this)), notice_(new QLabel(this)), area_(new QWidget(this)), reloadTimer_(new QTimer(this)),
      comments_(comments), commentBar_(new ReviewCommentBar(comments, this)), hintList_(new ReviewHintList(this)),
      rule_(savedSeenRule()) {
    setWindowTitle(tr("Review"));
    auto* layout = new QVBoxLayout(this);
    createToolbar(layout);
    createHandoffControls(layout);
    notice_->hide();
    notice_->setObjectName(QStringLiteral("reviewNotice"));
    notice_->setWordWrap(true);
    layout->addWidget(notice_);
    list_->setModel(model_);
    list_->setUniformItemSizes(true);
    list_->setTextElideMode(Qt::ElideMiddle);
    list_->setAccessibleName(tr("Changed files"));
    auto* areaLayout = new QVBoxLayout(area_);
    areaLayout->setContentsMargins(0, 0, 0, 0);
    areaLayout->addWidget(hintList_);
    connect(hintList_, &ReviewHintList::activated, this, &ReviewPanel::showHint);
    auto* splitter = new QSplitter(this);
    // 剩下幾處放在清單上面，工具列再窄也看得到 / What is left goes above the list, where a narrow toolbar cannot squeeze it out.
    auto* side = new QWidget(this);
    auto* sideLayout = new QVBoxLayout(side);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    status_->setWordWrap(true);
    sideLayout->addWidget(status_);
    sideLayout->addWidget(list_, 1);
    splitter->addWidget(side);
    splitter->addWidget(area_);
    splitter->setSizes({scaled(kListWidth), scaled(kDiffWidth)});
    layout->addWidget(splitter, 1);
    createComments(layout);
    setFocusProxy(list_);
    connect(list_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& index) {
        if (index.isValid() && index.row() != file_) {
            const std::optional<Place> unseen = nextUnseen({index.row(), -1});
            goTo(unseen && unseen->file == index.row() ? *unseen : Place{index.row(), 0});
        }
    });
    connect(list_, &QListView::activated, this, [this] { openCurrent(); });
    connect(bases_, &QComboBox::activated, this, &ReviewPanel::chooseBase);
    connect(queue_, &CheckpointQueue::recorded, this, [this](const Checkpoint& point) {
        if (point.kind == Checkpoint::Kind::Handoff) {
            review_.points.prepend(point);
            if (newer_) {
                newer_->points.prepend(point);
            }
            fillBases();
        }
    });
    reloadTimer_->setSingleShot(true);
    reloadTimer_->setInterval(kReloadMs);
    connect(reloadTimer_, &QTimer::timeout, this, &ReviewPanel::load);
    fillBases();
    updateStatus();
}

void ReviewPanel::createHandoffControls(QVBoxLayout* layout) {
    handoffControls_ = new QWidget(this);
    auto* row = new QHBoxLayout(handoffControls_);
    row->setContentsMargins(0, 0, 0, 0);
    handoffStatus_ = new QLabel(handoffControls_);
    handoffStatus_->setWordWrap(true);
    handoffStatus_->setTextFormat(Qt::PlainText);
    row->addWidget(handoffStatus_, 1);
    toggle_ = new QPushButton(handoffControls_);
    toggle_->setObjectName(QStringLiteral("toggleHandoff"));
    row->addWidget(toggle_);
    remember_ = new QPushButton(tr("Remember Current Version"), handoffControls_);
    remember_->setObjectName(QStringLiteral("rememberHandoff"));
    row->addWidget(remember_);
    connect(remember_, &QPushButton::clicked, this, [this] {
        active_.tree = review_.to;
        active_.time = QDateTime::currentDateTimeUtc();
        emit handoffConfirmed(active_.number, active_.tree, active_.time);
        if (review_.request.confirmedTree.isEmpty()) {
            updateHandoff(unseenCount());
        } else {
            ReviewRequest request = review_.request;
            request.confirmedTree = active_.tree;
            switchBase(request, active_);
        }
    });
    connect(toggle_, &QPushButton::clicked, this, [this] {
        ReviewRequest request = review_.request;
        request.confirmedTree = request.confirmedTree.isEmpty() ? active_.tree : QString();
        switchBase(request, active_);
    });
    layout->addWidget(handoffControls_);
}

void ReviewPanel::updateHandoff(int unseen) {
    handoffControls_->setVisible(active_.number > 0);
    if (!active_.number) {
        return;
    }
    const bool full = review_.request.confirmedTree.isEmpty();
    const QString start = tr("Since handoff #%1 (%2)").arg(active_.number).arg(timeText(review_.request.handoffTime));
    const QString previous = tr("Since confirmation (%1)").arg(timeText(active_.time));
    toggle_->setText(full ? previous : start);
    toggle_->setVisible(!active_.tree.isEmpty());
    toggle_->setEnabled(!loading_);
    remember_->setEnabled(!loading_);
    QString summary = full ? start : previous;
    if (!review_.request.scope.isEmpty()) {
        summary += u'\n' + tr("Outside scope since handoff: %1 files. This does not identify the author.").arg(review_.outside);
    }
    handoffStatus_->setText(summary);
    if (!loading_) {
        emit handoffInspected(active_.number, review_.to, full ? unseen : -1, review_.outside, static_cast<int>(review_.reconsider.size()));
    }
}

void ReviewPanel::createComments(QVBoxLayout* layout) {
    layout->addWidget(commentBar_);
    connect(commentBar_, &ReviewCommentBar::message, this, &ReviewPanel::message);
    connect(commentBar_, &ReviewCommentBar::activated, this, &ReviewPanel::showComment);
    connect(commentBar_, &ReviewCommentBar::sendRequested, this, &ReviewPanel::sendComments);
    connect(commentBar_, &ReviewCommentBar::draftRequested, this, &ReviewPanel::draftRequested);
    connect(commentBar_, &ReviewCommentBar::workflowRequested, this, &ReviewPanel::workflowRequested);
    connect(commentBar_, &ReviewCommentBar::filterChanged, this, &ReviewPanel::updateCommentMarks);
    // 寫完回到剛才看的地方，接著用單鍵操作 / Back to what was being read, so the single keys work on.
    connect(commentBar_, &ReviewCommentBar::composingEnded, this, [this] { diff_ != nullptr ? diff_->rightEditor()->setFocus() : list_->setFocus(); });
    connect(comments_, &ReviewCommentStore::changed, this, &ReviewPanel::updateCommentMarks);
    connect(comments_, &ReviewCommentStore::changed, this, [this] {
        if (active_.number || (pendingFilter_ && pendingFilter_->number)) {
            load();
        }
    });
}

QToolButton* ReviewPanel::addButton(IconId picture, const QString& text, const QList<QKeySequence>& keys, std::function<void()> action) {
    auto* button = new QToolButton(this);
    button->setText(text);
    button->setIcon(icon(picture));
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setAccessibleName(text);
    button->setToolTip(text + QStringLiteral("  ") + keys.first().toString(QKeySequence::NativeText));
    button->setFocusPolicy(Qt::TabFocus);
    if (action) {
        connect(button, &QToolButton::clicked, this, action);
    }
    addKeys(keys, [button] { button->click(); });
    return button;
}

void ReviewPanel::addKeys(const QList<QKeySequence>& keys, const std::function<void()>& action) {
    for (const QKeySequence& key : keys) {
        auto* shortcut = new QShortcut(key, this);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut, &QShortcut::activated, this, action);
    }
}

void ReviewPanel::createToolbar(QVBoxLayout* layout) {
    bases_->setAccessibleName(tr("Compare with"));
    bases_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    bases_->setMinimumContentsLength(kBaseChars);
    connect(bases_, &QComboBox::currentTextChanged, bases_, &QWidget::setToolTip);
    bases_->setFocusPolicy(Qt::TabFocus);
    auto* primary = new QWidget(this);
    auto* top = new QHBoxLayout(primary);
    top->setContentsMargins(0, 0, 0, 0);
    auto* seen = addButton(IconId::Check, tr("Mark Seen"), {QKeySequence(Qt::Key_M), QKeySequence(Qt::Key_Space)}, [this] { markSeen(false); });
    auto* revert = addButton(IconId::Undo, tr("Revert This Change"), {QKeySequence(Qt::Key_R)}, [this] { revertCurrent(); });
    auto* open = addButton(IconId::Edit, tr("Open in Editor"), {QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)}, [this] { openCurrent(); });
    revert->setText(tr("Revert"));
    open->setText(tr("Open"));
    for (QToolButton* button : {seen, revert, open}) {
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        top->addWidget(button);
    }
    auto* more = new QHBoxLayout;
    more->addStretch(1);
    more->addWidget(addButton(IconId::Todo, tr("Comment on This Line"), {QKeySequence(Qt::Key_C)}, [this] { comment(); }));
    // 這兩個的按鈕在意見清單旁邊 / The buttons for these two are beside the list of comments.
    addKeys({QKeySequence(Qt::SHIFT | Qt::Key_C)}, [this] { commentBar_->copyOpen(); });
    addKeys({QKeySequence(Qt::Key_T)}, [this] { commentBar_->sendOpen(); });
    auto* hint = addButton(IconId::Warning, tr("Next Hint"), {QKeySequence(Qt::Key_H)}, [this] { stepHint(1); });
    const QKeySequence previousHint(Qt::SHIFT | Qt::Key_H);
    addKeys({previousHint}, [this] { stepHint(-1); });
    hint->setToolTip(hint->toolTip() + u'\n' + tr("Previous Hint") + QStringLiteral("  ") + previousHint.toString(QKeySequence::NativeText));
    hint->setAccessibleDescription(hint->toolTip());
    more->addWidget(hint);
    more->addWidget(addButton(IconId::ArrowUp, tr("Previous Change"), {QKeySequence(Qt::Key_P)}, [this] { step(-1); }));
    more->addWidget(addButton(IconId::ArrowDown, tr("Next Change"), {QKeySequence(Qt::Key_N)}, [this] { step(1); }));
    more->addWidget(addButton(IconId::ArrowLeft, tr("Previous File"), {QKeySequence(Qt::Key_K)}, [this] { stepFile(-1); }));
    more->addWidget(addButton(IconId::ArrowRight, tr("Next File"), {QKeySequence(Qt::Key_J)}, [this] { stepFile(1); }));
    more->addWidget(addButton(IconId::File, tr("Mark File Seen"), {QKeySequence(Qt::SHIFT | Qt::Key_M)}, [this] { markSeen(true); }));
    more->addWidget(addButton(IconId::Rerun, tr("Undo Revert"), {QKeySequence(Qt::Key_U)}, [this] { undoLastRevert(); }));
    more->addWidget(addButton(IconId::Success, tr("Everything Reviewed"), {QKeySequence(Qt::SHIFT | Qt::Key_F)}, [this] { finish(); }));
    more->addWidget(addButton(IconId::Refresh, tr("Refresh"), {QKeySequence(Qt::Key_G)}, [this] { refresh(); }));
    fold_ = addButton(IconId::CollapseAll, tr("Fold Unchanged Lines"), {QKeySequence(Qt::Key_F)}, {});
    fold_->setObjectName(QStringLiteral("foldUnchanged"));
    fold_->setCheckable(true);
    connect(fold_, &QToolButton::toggled, this, [this](bool enabled) {
        if (diff_ != nullptr) {
            diff_->setFoldUnchanged(enabled);
        }
    });
    more->addWidget(fold_);
    more->addWidget(createRuleButton(IconId::Eye, QStringLiteral("countOwn"), tr("Count My Own Changes as Seen"), &SeenRule::own));
    QToolButton* space = createRuleButton(IconId::Spaces, QStringLiteral("ignoreSpace"), tr("Count Whitespace Changes as Seen"), &SeenRule::space);
    const QKeySequence spaceKey(Qt::Key_W);
    space->setToolTip(space->text() + QStringLiteral("  ") + spaceKey.toString(QKeySequence::NativeText));
    addKeys({spaceKey}, [space] { space->toggle(); });
    more->addWidget(space);
    auto* actions = wrappingRow();
    actions->addRow(primary, more);
    auto* row = wrappingRow();
    row->addRow(bases_, actions);
    layout->addLayout(row);
}

QToolButton* ReviewPanel::createRuleButton(IconId picture, const QString& name, const QString& text, bool SeenRule::*choice) {
    auto* button = new QToolButton(this);
    button->setObjectName(name);
    button->setIcon(icon(picture));
    button->setCheckable(true);
    button->setChecked(rule_.*choice);
    button->setText(text);
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setAccessibleName(button->text());
    button->setToolTip(button->text());
    button->setFocusPolicy(Qt::TabFocus);
    connect(button, &QToolButton::toggled, this, [this, choice](bool on) {
        SeenRule rule = rule_;
        rule.*choice = on;
        changeRule(rule);
    });
    return button;
}

void ReviewPanel::changeRule(SeenRule rule) {
    const bool aligns = rule.space != rule_.space;
    rule_ = rule;
    const auto settings = openSettings();
    settings->setValue(QLatin1StringView(settings_keys::kReviewCountOwn), rule.own);
    settings->setValue(QLatin1StringView(settings_keys::kReviewIgnoreSpace), rule.space);
    if (aligns && diff_ != nullptr) {
        // 只差空白的行要重新對齊 / Lines that differ only in space have to be aligned anew.
        showTexts(review_.files.at(file_), ReviewTexts(shownTexts_));
    }
    updateSeenMarks();
}

void ReviewPanel::reset() {
    ++generation_;
    review_ = {};
    newer_.reset();
    reverted_.clear();
    finishing_.clear();
    fork_.reset();
    request_ = {};
    active_ = {};
    commentBar_->setProject(queue_->project());
    commentBar_->setReconsider({});
    pendingFilter_.reset();
    commentBar_->setHandoff(0, {});
    wantedComment_ = 0;
    loading_ = loadAgain_ = reverting_ = false;
    hasShownDifference_ = false;
    ++shown_;
    shownLines_.clear();
    shownTexts_ = {};
    problems_.clear();
    forced_ = true;
    file_ = hunk_ = -1;
    reloadTimer_->stop();
    model_->reset(&review_);
    model_->seenChanged(rule_);
    notice_->hide();
    setView(nullptr);
    updateHints();
    fillBases();
    updateStatus();
    if (isVisible()) {
        load();
    }
}

void ReviewPanel::refresh() {
    if (newer_) {
        const Review next = *std::exchange(newer_, std::nullopt);
        apply(next, false);
        return;
    }
    forced_ = true;
    load();
}

void ReviewPanel::filesChanged() {
    // 看不見時等打開再讀；計時器在跑時不重設，連續修改也會更新
    // While hidden, wait until it is opened. A running timer is left alone so constant changes still get through.
    if (isVisible() && !reloadTimer_->isActive()) {
        reloadTimer_->start();
    }
}

bool ReviewPanel::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Space &&
        qobject_cast<QAbstractButton*>(focusWidget())) {
        event->accept();
        return true;
    }
    return QWidget::event(event);
}

void ReviewPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    commentBar_->setProject(queue_->project());
    if (!loading_) {
        load();
    }
}

void ReviewPanel::load() {
    if (!queue_->hasProject()) {
        updateStatus();
        return;
    }
    if (loading_) {
        loadAgain_ = true;
        return;
    }
    loading_ = true;
    // 審查面板可見時換專案不會再收到 showEvent / Switching projects in a visible panel doesn't send another showEvent.
    comments_->whenLoaded(this, [] {});
    updateStatus();
    auto result = std::make_shared<Review>();
    const auto& filter = pendingFilter_ ? *pendingFilter_ : active_;
    QList<ReviewComment> handled;
    for (int id : filter.ids) {
        if (const auto* comment = comments_->find(id); comment && comment->handled) {
            handled.append(*comment);
        }
    }
    queue_->run(this, [result, request = request_, handled](const CheckpointStore& store, const QString& error) {
        if (store.isValid()) {
            *result = readReview(store, request, handled);
        } else {
            result->error = error;
        }
    }, [this, result, generation = generation_, selection = selection_] {
        if (generation != generation_) {
            return;
        }
        loading_ = false;
        if (selection == selection_) {
            accept(std::move(*result));
            findFork();
        } else if (!loadAgain_) {
            updateStatus();
        }
        if (std::exchange(loadAgain_, false)) {
            load();
        }
    });
}

void ReviewPanel::findFork() {
    // 只給選單用，所以等差異畫好再查 / Only the menu needs it, so it waits until the differences are shown.
    auto fork = std::make_shared<std::optional<ForkPoint>>();
    queue_->run(this, [fork](const CheckpointStore& store, const QString&) { *fork = store.isValid() ? forkPoint(store) : std::nullopt; }, [this, fork] {
        if (fork->has_value() != fork_.has_value() || (*fork && ((*fork)->branch != fork_->branch || (*fork)->tree != fork_->tree))) {
            fork_ = *fork;
            fillBases();
        }
    });
}

void ReviewPanel::accept(Review review) {
    if (!review.error.isEmpty()) {
        if (pendingFilter_ && !review_.to.isEmpty()) {
            request_ = review_.request;
            wantedComment_ = 0;
            pendingFilter_.reset();
            forced_ = false;
        }
        fillBases();
        notice_->setText(review.error);
        notice_->show();
        updateStatus();
        return;
    }
    if (pendingFilter_) {
        active_ = *pendingFilter_;
        commentBar_->setHandoff(pendingFilter_->number, pendingFilter_->ids);
        pendingFilter_.reset();
    }
    const bool forced = std::exchange(forced_, false) || review.request != review_.request || file_ < 0;
    if (!forced && review.from == review_.from && review.to == review_.to) {
        review_.reconsider = review.reconsider;
        commentBar_->setReconsider(review_.reconsider);
        newer_.reset();
        if (review_.points != review.points) {
            review_.points = review.points;
            fillBases();
        }
        review_.skippedFiles = review.skippedFiles;
        showSkipped();
        updateStatus();
        return;
    }
    // 標記可能在讀取時才按下，以畫面上的為準 / Marks made while this was being read are kept.
    if (review.from == review_.from) {
        review.seen += review_.seen;
    }
    const auto same = [this, &review] {
        const auto found = std::find_if(review.files.cbegin(), review.files.cend(), [this](const ReviewFile& file) { return file.change.path == review_.files.at(file_).change.path; });
        return found != review.files.cend() && found->change == review_.files.at(file_).change;
    };
    const bool keepView = !forced && same();
    if (!forced && !keepView) {
        newer_ = std::move(review);
        notice_->setText(tr("The file you are reading has changed. Press G to see the new version."));
        notice_->show();
        updateStatus();
        return;
    }
    newer_.reset();
    apply(std::move(review), keepView);
}

void ReviewPanel::showSkipped() {
    notice_->setText(review_.skippedFiles ? tr("Some new files are not shown here: they are too large, too many or could not be read.") : QString());
    notice_->setVisible(review_.skippedFiles);
}

void ReviewPanel::apply(Review review, bool keepView) {
    const QString path = file_ >= 0 ? review_.files.at(file_).change.path : QString();
    const QByteArray id = file_ >= 0 && hunk_ >= 0 ? review_.files.at(file_).hunks.value(hunk_).id : QByteArray();
    const int oldFile = file_;
    const int oldHunk = hunk_;
    review.seen += review_.from == review.from ? review_.seen : QSet<QByteArray>();
    finishing_.remove(review_.to);
    review_ = std::move(review);
    commentBar_->setReconsider(review_.reconsider);
    model_->reset(&review_);
    showSkipped();
    fillBases();
    file_ = path.isEmpty() ? -1 : fileIndex(path);
    if (keepView && file_ >= 0) {
        const QSignalBlocker quiet(list_->selectionModel());
        list_->setCurrentIndex(model_->index(file_));
        updateSeenMarks();
        updateStatus();
        updateHints();
        // 這個檔案沒變，但別的檔案變了也會影響它的問題 / This file is the same, but changes in others affect its problems.
        askForProblems();
        return;
    }
    Place target{file_, -1};
    const ReviewComment* wanted = comments_->find(wantedComment_);
    const int wantedFile = wanted != nullptr ? fileIndex(wanted->path) : -1;
    if (wanted != nullptr && wantedFile < 0) {
        wantedComment_ = 0;
        emit message(tr("%1 has not changed since the comment was written.").arg(wanted->path));
    }
    if (wantedFile >= 0) {
        target = {wantedFile, 0};
    } else if (file_ >= 0) {
        const auto& hunks = review_.files.at(file_).hunks;
        const auto found = std::find_if(hunks.cbegin(), hunks.cend(), [&id](const ReviewHunk& hunk) { return hunk.id == id; });
        // 那一處不見了就停在原來的位置附近 / When that change is gone, stay close to where it was.
        target.hunk = found != hunks.cend() ? static_cast<int>(found - hunks.cbegin()) : std::min<int>(std::max(oldHunk, 0), static_cast<int>(hunks.size()) - 1);
    } else if (!review_.files.isEmpty()) {
        const Place before{std::clamp<int>(oldFile, 0, static_cast<int>(review_.files.size()) - 1), -1};
        target = nextUnseen(before).value_or(Place{before.file, 0});
    }
    file_ = hunk_ = -1;
    goTo(target);
}

int ReviewPanel::fileIndex(const QString& path) const {
    const auto found = std::find_if(review_.files.cbegin(), review_.files.cend(), [&path](const ReviewFile& file) { return file.change.path == path; });
    return found == review_.files.cend() ? -1 : static_cast<int>(found - review_.files.cbegin());
}

void ReviewPanel::setView(QWidget* view) {
    // 換掉有焦點的檢視時把焦點接過去，否則單鍵快捷鍵會失效
    // Hand the focus on when the focused view is replaced, or the single-key shortcuts would stop working.
    const bool focused = isAncestorOf(focusWidget()) && !list_->hasFocus() && isVisible();
    if (view_ != nullptr) {
        view_->hide();
        view_->deleteLater();
    }
    view_ = view;
    diff_ = nullptr;
    if (view != nullptr) {
        static_cast<QVBoxLayout*>(area_->layout())->addWidget(view, 1);
    }
    if (focused) {
        list_->setFocus();
    }
}

void ReviewPanel::goTo(Place place, HintTarget target) {
    if (place.file < 0 || place.file >= review_.files.size()) {
        file_ = hunk_ = -1;
        setView(nullptr);
        updateHints();
        updateStatus();
        emit differenceShown();
        return;
    }
    const ReviewFile& file = review_.files.at(place.file);
    const bool sameFile = place.file == file_ && view_ != nullptr;
    file_ = place.file;
    hunk_ = std::clamp<int>(place.hunk, 0, static_cast<int>(file.hunks.size()) - 1);
    {
        const QSignalBlocker quiet(list_->selectionModel());
        list_->setCurrentIndex(model_->index(file_));
        list_->viewport()->update();
    }
    updateStatus();
    if (sameFile) {
        if (diff_ != nullptr) {
            diff_->selectHunk(hunk_);
        }
        return;
    }
    readFile(file, target);
}

void ReviewPanel::readFile(const ReviewFile& file, HintTarget target) {
    // 上一個檔案留在畫面上，直到新的讀好；但它晚到的比對結果不能再移動位置，那會指到新檔案裡不存在的地方
    // The last file stays on screen until the new one has been read, but its late result must no longer move the place: that could point
    // to a change which the new file does not have.
    diff_ = nullptr;
    const quint64 request = ++shown_;
    shownTexts_ = {};
    problems_.clear();
    problemsMissing_ = false;
    updateHints();
    if (file.whole && isChangedImage(file.change)) {
        readImages(file);
        return;
    }
    const ReviewTexts preview = review_.previews.value(file.change.path);
    if (file.whole || review_.firstPath == file.change.path) {
        showTexts(file, preview, target);
        return;
    }
    auto texts = std::make_shared<ReviewTexts>(preview);
    const auto display = [this, texts, request, target, path = file.change.path] {
        if (request == shown_ && file_ >= 0 && review_.files.at(file_).change.path == path) {
            showTexts(review_.files.at(file_), *texts, target);
        }
    };
    if (preview.valid) {
        // 連按時略過已經翻走的檔案 / A burst of keys can pass over files before they need a view.
        QTimer::singleShot(kPreviewDelayMs, this, display);
    } else {
        queue_->run(this, [texts, change = file.change](const CheckpointStore& store, const QString&) { *texts = readReviewTexts(store, change); }, display);
    }
}

void ReviewPanel::readImages(const ReviewFile& file) {
    using Contents = QHash<QByteArray, QByteArray>;
    auto contents = std::make_shared<Contents>();
    queue_->run(this, [contents, change = file.change](const CheckpointStore& store, const QString&) { *contents = readBlobs(store, {change.oldBlob, change.newBlob}, kMaxImageBytes); },
                [this, contents, request = shown_, change = file.change, base = comparisonLabel()] {
        if (request != shown_ || file_ < 0 || review_.files.at(file_).change != change) {
            return;
        }
        const auto missing = [&contents](const QByteArray& blob) { return !blob.isEmpty() && !contents->contains(blob); };
        if (missing(change.oldBlob) || missing(change.newBlob)) {
            showTexts(review_.files.at(file_), {});
            return;
        }
        wantedComment_ = 0;
        setView(new ImageComparison({change.oldPath + QStringLiteral("  ·  ") + base, change.oldPath, contents->value(change.oldBlob)},
                                    {change.path, change.path, contents->value(change.newBlob)}, area_));
        emit differenceShown();
    });
}

QString ReviewPanel::describeWhole(const ReviewFile& file) const {
    const TreeChange& change = file.change;
    if (change.isSubmodule()) {
        return tr("The submodule %1 points to another commit.").arg(change.path);
    }
    if (change.kind == TreeChange::Kind::Renamed && change.oldBlob == change.newBlob) {
        return tr("%1 was renamed to %2 without other changes.").arg(change.oldPath, change.path);
    }
    if (change.binary) {
        return tr("%1 is a binary file.").arg(change.path);
    }
    if (change.oldMode != change.newMode && change.oldBlob == change.newBlob) {
        return tr("The permissions of %1 changed.").arg(change.path);
    }
    return change.added + change.removed > 0 ? tr("%1 is too large to compare here.").arg(change.path)
                                             : tr("%1 has no visible text changes. Its encoding or line endings may differ.").arg(change.path);
}

QString ReviewPanel::comparisonLabel() const {
    return review_.request.confirmedTree.isEmpty() ? bases_->currentText() : tr("Since confirmation (%1)").arg(timeText(active_.time));
}

void ReviewPanel::showTexts(const ReviewFile& file, const ReviewTexts& texts, HintTarget target) {
    const bool focused = isAncestorOf(focusWidget()) && !list_->hasFocus();
    shownLines_ = texts.after.split(u'\n');
    shownTexts_ = texts;
    updateHints();
    askForProblems();
    if (!texts.valid) {
        wantedComment_ = 0;
        auto* label = new QLabel(describeWhole(file), area_);
        label->setAlignment(Qt::AlignCenter);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        setView(label);
        emit differenceShown();
        return;
    }
    auto* diff = new DiffView(area_, file.change.oldPath + QStringLiteral("  ·  ") + comparisonLabel(), texts.before, file.change.path, texts.after, DiffView::Mode::Revisions,
                              rule_.space ? std::optional(spaceMeaning(file.change.path)) : std::nullopt);
    diff->setObjectName(QStringLiteral("reviewDiff"));
    diff->useExternalNavigation(hunk_);
    diff->setFoldUnchanged(fold_->isChecked());
    setView(diff);
    diff_ = diff;
    updateSeenMarks();
    updateCommentMarks();
    updateHints();
    diff->onCurrentChanged = [this, diff, target, first = true]() mutable {
        if (diff != diff_) {
            return;
        }
        if (diff->currentHunk() >= 0 && diff->currentHunk() != hunk_ && diff->currentHunk() < review_.files.at(file_).hunks.size()) {
            hunk_ = diff->currentHunk();
            updateStatus();
        }
        if (std::exchange(first, false)) {
            hasShownDifference_ = true;
            if (const ReviewComment* wanted = comments_->find(std::exchange(wantedComment_, 0))) {
                diff->showRightLine(lineOf(*wanted));
            } else if (target != HintTarget::None) {
                hintList_->activate(target == HintTarget::First ? 0 : hintList_->count() - 1);
            }
            emit differenceShown();
        }
    };
    if (focused || focusWidget() == nullptr) {
        diff->rightEditor()->setFocus();
    }
}

bool ReviewPanel::isSeen(Place place) const {
    return review_.isSeen(review_.files.at(place.file).hunks.at(place.hunk).id, rule_);
}

std::optional<ReviewPanel::Place> ReviewPanel::nextUnseen(Place from) const {
    // 從下一處找到最後，再從頭找到這裡 / Search from the next change to the end, then from the start up to here.
    const int count = static_cast<int>(review_.files.size());
    for (int step = 0; step <= count && count > 0; ++step) {
        const int file = (std::max(from.file, 0) + step) % count;
        for (int hunk = step == 0 ? from.hunk + 1 : 0; hunk < review_.files.at(file).hunks.size(); ++hunk) {
            if (!isSeen({file, hunk})) {
                return Place{file, hunk};
            }
        }
    }
    return std::nullopt;
}

int ReviewPanel::unseenCount() const {
    int count = 0;
    for (const ReviewFile& file : review_.files) {
        count += static_cast<int>(std::count_if(file.hunks.cbegin(), file.hunks.cend(), [this](const ReviewHunk& hunk) { return !review_.isSeen(hunk.id, rule_); }));
    }
    return count;
}

void ReviewPanel::step(int direction) {
    if (file_ < 0) {
        return;
    }
    const int count = static_cast<int>(review_.files.size());
    const int hunk = hunk_ + direction;
    if (hunk >= 0 && hunk < review_.files.at(file_).hunks.size()) {
        goTo({file_, hunk});
        return;
    }
    const int file = (file_ + direction + count) % count;
    goTo({file, direction > 0 ? 0 : static_cast<int>(review_.files.at(file).hunks.size()) - 1});
}

void ReviewPanel::stepFile(int direction) {
    if (newer_) {
        refresh();
    }
    if (file_ >= 0) {
        const int count = static_cast<int>(review_.files.size());
        goTo({(file_ + direction + count) % count, 0});
    }
}

void ReviewPanel::markSeen(bool wholeFile) {
    if (file_ < 0 || finishing_.contains(review_.to)) {
        return;
    }
    const QList<ReviewHunk>& hunks = review_.files.at(file_).hunks;
    for (int i = wholeFile ? 0 : hunk_; i < (wholeFile ? hunks.size() : hunk_ + 1); ++i) {
        review_.seen.insert(hunks.at(i).id);
    }
    const ReviewFile& current = review_.files.at(file_);
    const ReviewTexts texts = shownTexts_.valid ? shownTexts_ : review_.previews.value(current.change.path);
    queue_->keep([seen = review_.seen, change = current.change, texts](const CheckpointStore& store, const QString&) {
        if (store.isValid()) {
            saveSeen(store, seen);
            if (texts.valid) {
                recordSeenTexts(store, change, texts, seen);
            }
        }
    });
    // 按鍵比畫面快時才需另讀 Git，換專案可取消這次讀取 / Only keys ahead of the display need another, cancellable Git read.
    if (!texts.valid && !current.whole) {
        queue_->run(this, [seen = review_.seen, change = current.change](const CheckpointStore& store, const QString&) {
            recordSeenTexts(store, change, {}, seen);
        });
    }
    updateSeenMarks();
    const std::optional<Place> next = nextUnseen({file_, hunk_});
    if (!next) {
        // 有更新的內容還沒看，就先看它 / Newer content that was not seen yet comes first.
        if (newer_) {
            refresh();
        } else if (review_.request.base == ReviewBase::LastReviewed) {
            recordFinished();
        }
        updateStatus();
        return;
    }
    if (newer_ && next->file != file_) {
        const QString path = review_.files.at(next->file).change.path;
        const Review newest = *std::exchange(newer_, std::nullopt);
        apply(newest, false);
        const int file = fileIndex(path);
        goTo(nextUnseen({std::max(file, 0), -1}).value_or(Place{std::max(file, 0), 0}));
        return;
    }
    goTo(*next);
}

void ReviewPanel::finish() {
    if (review_.to.isEmpty() || finishing_.contains(review_.to) || (review_.reviewed && review_.reviewed->tree == review_.to && review_.files.isEmpty())) {
        return;
    }
    for (const ReviewFile& file : std::as_const(review_.files)) {
        for (const ReviewHunk& hunk : file.hunks) {
            review_.seen.insert(hunk.id);
        }
    }
    updateSeenMarks();
    if (review_.request.handoffTime.isValid()) {
        finishing_.insert(review_.to);
        auto saved = std::make_shared<bool>(false);
        queue_->keep([saved, seen = review_.seen](const CheckpointStore& store, const QString&) {
            *saved = store.isValid() && saveSeen(store, seen);
        }, this, [this, saved, tree = review_.to] {
            finishing_.remove(tree);
            emit message(*saved ? tr("Handoff reviewed. The last review is unchanged.") : tr("The review could not be saved."));
        });
        return;
    }
    recordFinished();
}

void ReviewPanel::recordFinished() {
    // 記下的是畫面上這份內容，不是磁碟現在的內容：審查時又改的部分下次還會出現
    // What is recorded is the content on screen, not what is on disk now, so later changes show up next time.
    const QString tree = review_.to;
    finishing_.insert(tree);
    auto point = std::make_shared<std::optional<Checkpoint>>();
    queue_->keep([point, tree](const CheckpointStore& store, const QString&) {
        if (store.isValid()) {
            *point = finishReview(store, tree);
        }
    }, this, [this, tree, point, reviewed = comments_->comments(), selection = selection_] {
        // 寫完到畫面更新之間仍可能收到按鍵，換掉比較時才解除 / Keep ignoring repeats until the saved comparison leaves the screen.
        if (!*point || selection != selection_ || tree != review_.to) {
            finishing_.remove(tree);
        }
        if (*point) {
            comments_->removeHandled(reviewed);
        }
        if (selection == selection_) {
            emit message(*point ? tr("Everything is reviewed. The next review starts from here.") : tr("The review could not be saved."));
            forced_ = true;
            load();
        }
    });
}

void ReviewPanel::updateSeenMarks() {
    model_->seenChanged(rule_);
    if (diff_ != nullptr && file_ >= 0) {
        QSet<int> seen;
        const QList<ReviewHunk>& hunks = review_.files.at(file_).hunks;
        for (int i = 0; i < hunks.size(); ++i) {
            if (review_.isSeen(hunks.at(i).id, rule_)) {
                seen.insert(i);
            }
        }
        diff_->setSeen(seen);
    }
    updateStatus();
}

int ReviewPanel::lineOf(const ReviewComment& comment) const {
    if (review_.reconsider.contains(comment.id)) {
        return std::max(0, review_.reconsider.value(comment.id) - 1);
    }
    return locateComment(comment, shownLines_).value_or(comment.line) - 1;
}

void ReviewPanel::updateCommentMarks() {
    if (diff_ == nullptr || file_ < 0) {
        return;
    }
    const QString path = review_.files.at(file_).change.path;
    QSet<int> lines;
    for (const ReviewComment& comment : comments_->comments()) {
        if (!comment.handled && comment.path == path && commentBar_->includes(comment.id)) {
            const int first = lineOf(comment);
            const auto end = std::min<qint64>(shownLines_.size(), qint64(first) + (comment.deletedLine ? 1 : comment.lines));
            for (int line = first; line < end; ++line) {
                lines.insert(line);
            }
        }
    }
    diff_->setCommented(lines);
}

void ReviewPanel::comment() {
    if (file_ < 0) {
        return;
    }
    const ReviewFile& file = review_.files.at(file_);
    ReviewComment draft;
    draft.path = file.change.path;
    draft.tree = review_.to;
    if (const std::optional<DiffView::Lines> lines = diff_ != nullptr ? diff_->selectedLines() : std::nullopt) {
        draft.line = lines->number + 1;
        draft.lines = lines->count;
        draft.code = lines->text;
        draft.deletedLine = lines->deleted;
    } else {
        draft.line = 1;
    }
    commentBar_->compose(draft);
}

void ReviewPanel::showComment(int id) {
    const ReviewComment* comment = comments_->find(id);
    if (comment == nullptr) {
        return;
    }
    wantedComment_ = id;
    // 處理過的意見要看的是「寫了之後改了什麼」 / For a handled comment, what matters is what has changed since it was written.
    const ReviewRequest since{ReviewBase::Point, comment->tree};
    if (!active_.number && comment->handled && !comment->tree.isEmpty() && request_ != since) {
        switchBase(since, {}, id);
        return;
    }
    int file = fileIndex(comment->path);
    if (file < 0 && active_.number) {
        for (int i = 0; i < review_.files.size(); ++i) {
            if (review_.files.at(i).change.oldPath == comment->path) {
                file = i;
                break;
            }
        }
    }
    if (file < 0) {
        wantedComment_ = 0;
        emit message(tr("%1 has no changes in this comparison.").arg(comment->path));
    } else if (file == file_ && diff_ != nullptr) {
        wantedComment_ = 0;
        diff_->showRightLine(lineOf(*comment));
    } else {
        goTo({file, 0});
    }
}

void ReviewPanel::askForProblems() {
    if (!hooks_.problems || !shownTexts_.valid || file_ < 0 || review_.files.at(file_).change.kind == TreeChange::Kind::Deleted) {
        return;
    }
    QTimer::singleShot(kProblemDelayMs, this, [this, request = shown_] {
        if (request != shown_ || file_ < 0) {
            return;
        }
        hooks_.problems(review_.files.at(file_).change.path, shownTexts_.after, [panel = QPointer<ReviewPanel>(this), request](const QList<Diagnostic>& found, bool complete) {
            if (!panel || request != panel->shown_ || panel->file_ < 0) {
                return;
            }
            panel->problems_ = problemHints(found, panel->shownTexts_.before, panel->shownTexts_.after, ranges(panel->review_.files.at(panel->file_)));
            panel->problemsMissing_ = !complete;
            panel->updateHints();
        });
    });
}

void ReviewPanel::coverageChanged() {
    updateHints();
}

void ReviewPanel::updateHints() {
    if (file_ < 0 || file_ >= review_.files.size()) {
        hintList_->setHints({}, {}, {});
        return;
    }
    const ReviewFile& file = review_.files.at(file_);
    QList<ReviewHint> hints = file.hints + problems_;
    QStringList notes;
    if (hooks_.coverage && shownTexts_.valid) {
        bool outdated = false;
        const QList<CoverageMark> marks = hooks_.coverage(file.change.path, &outdated);
        if (outdated) {
            notes.append(tr("This file has changed since coverage was measured. Measure it again to see which lines did not run."));
        } else {
            hints += coverageHints(marks, ranges(file));
        }
    }
    if (problemsMissing_) {
        notes.append(tr("This file could not be checked for problems."));
    }
    std::stable_sort(hints.begin(), hints.end(), [](const ReviewHint& a, const ReviewHint& b) { return a.line < b.line; });
    hintList_->setHints(file.change.path, hints, notes.join(u'\n'));
    if (diff_ != nullptr) {
        QSet<int> lines;
        for (const ReviewHint& hint : std::as_const(hints)) {
            lines.insert(hint.line);
        }
        diff_->setHinted(lines);
    }
}

void ReviewPanel::showHint(const ReviewHint& hint) {
    if (diff_ == nullptr || file_ < 0) {
        return;
    }
    // 內容被刪掉的地方，右邊沒有那一行，移到那一處修改 / Where content was deleted the right side has no such line, so go to the change.
    const QList<DiffHunk> changes = ranges(review_.files.at(file_));
    const auto deleted = std::find_if(changes.cbegin(), changes.cend(), [&hint](const DiffHunk& change) { return change.currentCount == 0 && change.currentStart == hint.line; });
    if (hint.line < 0 || deleted != changes.cend()) {
        diff_->selectHunk(hint.line < 0 ? 0 : static_cast<int>(deleted - changes.cbegin()));
    } else {
        diff_->showRightLine(hint.line);
    }
    diff_->rightEditor()->setFocus();
}

void ReviewPanel::stepHint(int direction) {
    const int hints = hintList_->count();
    const int edge = direction > 0 ? 0 : hints - 1;
    const int current = hintList_->current();
    const int next = current < 0 ? edge : current + direction;
    if (diff_ != nullptr && next >= 0 && next < hints) {
        hintList_->activate(next);
        return;
    }
    const int count = static_cast<int>(review_.files.size());
    for (int step = 1; step < count; ++step) {
        const int file = (file_ + direction * step + count) % count;
        if (!review_.files.at(file).hints.isEmpty()) {
            goTo({file, 0}, direction > 0 ? HintTarget::First : HintTarget::Last);
            return;
        }
    }
    if (hints > 0) {
        hintList_->activate(edge);
    } else {
        emit message(tr("There are no hints. That does not mean there are no problems."));
    }
}

void ReviewPanel::sendComments(const QString& text) {
    hooks_.sendToAgent(text);
}

void ReviewPanel::revertCurrent() {
    if (file_ < 0 || reverting_) {
        return;
    }
    const ReviewFile file = review_.files.at(file_);
    if (hooks_.hasUnsavedChanges(file.change.path)) {
        emit message(tr("%1 has unsaved changes. Save it first.").arg(file.change.path));
        return;
    }
    if (file.change.kind == TreeChange::Kind::Renamed && hooks_.hasUnsavedChanges(file.change.oldPath)) {
        emit message(tr("%1 has unsaved changes. Save it first.").arg(file.change.oldPath));
        return;
    }
    reverting_ = true;
    auto result = std::make_shared<RevertResult>();
    queue_->run(this, [result, file, id = file.hunks.at(hunk_).id](const CheckpointStore& store, const QString&) { *result = revertReviewed(store, file, id); },
                [this, result, path = file.change.path] {
        reverting_ = false;
        // 中途失敗時已寫入的部分也要能復原 / A revert that failed half-way can still be undone.
        if (!result->files.isEmpty()) {
            reverted_.append(result->files);
            reverted_ = reverted_.mid(std::max<qsizetype>(0, reverted_.size() - kMaxUndo));
        }
        emit message(result->error.isEmpty() ? tr("Reverted a change in %1. Press U to undo.").arg(path) : result->error);
        newer_.reset();
        forced_ = true;
        load();
    });
}

void ReviewPanel::undoLastRevert() {
    if (reverted_.isEmpty() || reverting_) {
        return;
    }
    const QList<RevertedFile> files = reverted_.last();
    for (const RevertedFile& file : files) {
        if (hooks_.hasUnsavedChanges(file.path)) {
            emit message(tr("%1 has unsaved changes. Save it first.").arg(file.path));
            return;
        }
    }
    reverting_ = true;
    auto error = std::make_shared<QString>();
    queue_->run(this, [error, files](const CheckpointStore& store, const QString&) { *error = undoRevert(store, files); }, [this, error] {
        reverting_ = false;
        if (error->isEmpty()) {
            reverted_.removeLast();
        }
        emit message(error->isEmpty() ? tr("The change is back.") : *error);
        newer_.reset();
        forced_ = true;
        load();
    });
}

void ReviewPanel::openCurrent() {
    if (commentBar_->listHasFocus()) {
        showComment(commentBar_->currentId());
        return;
    }
    if (hintList_->listHasFocus()) {
        hintList_->activate(hintList_->current());
        return;
    }
    if (file_ < 0) {
        return;
    }
    const ReviewFile& file = review_.files.at(file_);
    if (file.change.kind == TreeChange::Kind::Deleted || file.change.isSubmodule()) {
        emit message(tr("%1 cannot be opened because it was deleted or is a submodule.").arg(file.change.path));
        return;
    }
    const int atCursor = diff_ != nullptr ? diff_->rightLineAtCursor() : -1;
    hooks_.openFile(file.change.path, atCursor >= 0 ? atCursor : file.hunks.value(hunk_).range.currentStart);
}

void ReviewPanel::reviewHandoff(int number, const Checkpoint& point, const QList<int>& commentIds, const QString& confirmedTree,
                                const QDateTime& confirmedAt, const QStringList& scope) {
    if (point.kind != Checkpoint::Kind::Handoff || point.tree.isEmpty() || !point.time.isValid()) {
        ++selection_;
        loadAgain_ = false;
        request_ = review_.request;
        pendingFilter_.reset();
        wantedComment_ = 0;
        fillBases();
        notice_->setText(tr("This handoff checkpoint is no longer available. Choose another comparison."));
        notice_->show();
        return;
    }
    switchBase({ReviewBase::Point, point.tree, point.time, {}, scope}, {number, commentIds, confirmedTree, confirmedAt});
}

void ReviewPanel::switchBase(const ReviewRequest& request, CommentFilter filter, int wantedComment) {
    ++selection_;
    request_ = request;
    pendingFilter_ = std::move(filter);
    wantedComment_ = wantedComment;
    forced_ = true;
    newer_.reset();
    reloadTimer_->stop();
    load();
}

void ReviewPanel::chooseBase(int index) {
    const ReviewRequest chosen{static_cast<ReviewBase>(bases_->itemData(index).toInt()), bases_->itemData(index, kPointRole).toString(),
                               bases_->itemData(index, kHandoffTimeRole).toDateTime()};
    if (active_.number && chosen.tree == review_.request.tree && chosen.handoffTime == review_.request.handoffTime) {
        ReviewRequest full = chosen;
        full.scope = review_.request.scope;
        if (full != request_) {
            switchBase(full, active_);
        }
    } else if (chosen != request_) {
        switchBase(chosen, {});
    }
}

void ReviewPanel::fillBases() {
    const QSignalBlocker quiet(bases_);
    bases_->clear();
    const auto add = [this](const QString& text, ReviewBase base, const QString& tree = {}, const QDateTime& handoffTime = {}) {
        bases_->addItem(text, static_cast<int>(base));
        bases_->setItemData(bases_->count() - 1, tree, kPointRole);
        if (handoffTime.isValid()) {
            bases_->setItemData(bases_->count() - 1, handoffTime, kHandoffTimeRole);
            bases_->setItemData(bases_->count() - 1, queue_->project(), Qt::ToolTipRole);
        }
        if (request_.base == base && request_.tree == tree && request_.handoffTime == handoffTime) {
            bases_->setCurrentIndex(bases_->count() - 1);
        }
    };
    const auto last = std::find_if(review_.points.cbegin(), review_.points.cend(), [](const Checkpoint& point) { return point.kind == Checkpoint::Kind::Reviewed; });
    const bool wholeBranch = request_.base == ReviewBase::LastReviewed && review_.fork;
    add(last != review_.points.cend() ? tr("Since my last review (%1)").arg(timeText(last->time))
        : wholeBranch ? tr("Since this branch left %1 (no review yet)").arg(review_.fork->branch) : tr("Since my last review (none yet)"), ReviewBase::LastReviewed);
    add(tr("Since the last commit"), ReviewBase::LastCommit);
    if (fork_) {
        add(tr("Since this branch left %1").arg(fork_->branch), ReviewBase::ForkPoint);
    }
    int listed = 0;
    for (const Checkpoint& point : std::as_const(review_.points)) {
        if (point.kind == Checkpoint::Kind::Handoff) {
            const QString when = point.time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
            add(tr("Before handoff · %1").arg(when), ReviewBase::Point, point.tree, point.time);
            continue;
        }
        if (++listed > kMaxListedPoints) {
            continue;
        }
        const QString what = point.kind == Checkpoint::Kind::Reviewed ? tr("reviewed") : point.kind == Checkpoint::Kind::BeforeRevert ? tr("before reverting %1").arg(point.label)
                                                                                                                                      : tr("automatic checkpoint");
        add(tr("Since %1, %2").arg(timeText(point.time), what), ReviewBase::Point, point.tree);
    }
    if (request_.handoffTime.isValid() && !bases_->currentData(kHandoffTimeRole).toDateTime().isValid()) {
        bases_->setCurrentIndex(-1);
    }
}

void ReviewPanel::updateStatus() {
    int total = 0;
    int own = 0;
    int space = 0;
    for (const ReviewFile& file : std::as_const(review_.files)) {
        total += static_cast<int>(file.hunks.size());
        for (const ReviewHunk& hunk : file.hunks) {
            const bool isOwn = review_.isSeen(hunk.id, {rule_.own, false});
            own += isOwn && !review_.seen.contains(hunk.id) ? 1 : 0;
            space += !isOwn && review_.isSeen(hunk.id, rule_) ? 1 : 0;
        }
    }
    const int unseen = unseenCount();
    if (!queue_->hasProject()) {
        status_->setText(tr("Open a project to review its changes."));
    } else if (review_.to.isEmpty()) {
        status_->setText(loading_ ? tr("Reading the changes…") : QString());
    } else if (total == 0) {
        status_->setText(tr("Nothing has changed."));
    } else {
        QString text = unseen == 0 ? tr("Everything is seen: %1 changes in %2 files").arg(total).arg(review_.files.size())
                                         : tr("%1 of %2 changes left, %3 files").arg(unseen).arg(total).arg(review_.files.size());
        // 說清楚哪些是自動算看過的 / Say how many were counted as seen without a look.
        text += own == 0 ? QString() : u'\n' + tr("Your own, counted as seen: %1").arg(own);
        text += space == 0 ? QString() : u'\n' + tr("Whitespace only, counted as seen: %1").arg(space);
        status_->setText(text);
    }
    emit unseenChanged(unseen);
    updateHandoff(unseen);
}

}  // namespace je
