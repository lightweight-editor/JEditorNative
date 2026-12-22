#include "ui/GitLogPanel.h"
#include "ui/IconButton.h"
#include "ui/ItemViewKeys.h"

#include "core/GitRepository.h"
#include "core/GitHistory.h"
#include "core/GitCommit.h"
#include "ui/GitExtras.h"
#include "ui/GitRebaseFlow.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScrollBar>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kFilterDelayMs = 400;
constexpr int kHashRole = Qt::UserRole + 1;
constexpr int kRowRole = Qt::UserRole + 2;
constexpr int kPathRole = Qt::UserRole + 3;
constexpr int kOldPathRole = Qt::UserRole + 4;
constexpr int kFilesPreviewLimit = 300;
constexpr int kLaneDesignWidth = 14;
constexpr int kNodeDesignSize = 7;
constexpr int kRefPadding = 4;
constexpr int kRefMaxDesignWidth = 140;
constexpr int kRefDesignInset = 2;
constexpr int kRefDesignRadius = 3;
// 標籤比分支的底色深一點，一眼就分得出來 / Tags are drawn a little darker than branches so they stand apart.
constexpr int kTagDarker = 160;
constexpr int kBranchDarker = 130;
constexpr int kBarDesignMarginX = 4;
constexpr int kBarDesignMarginY = 2;
constexpr int kSubjectColumn = 0;
constexpr int kAuthorColumn = 1;
constexpr int kDateColumn = 2;
constexpr int kHashColumn = 3;
constexpr int kShortHashDisplay = 8;
const QString kAllBranches = QStringLiteral("--all");

// 每條線一個顏色，循環使用 / One colour per lane, reused in a cycle.
QColor laneColour(int lane) {
    static const QColor colours[] = {QColor(0x54, 0x8a, 0xf7), QColor(0x5f, 0xb8, 0x65), QColor(0xe0, 0xa9, 0x56),
                                     QColor(0xc7, 0x7d, 0xbb), QColor(0x2a, 0xac, 0xb8), QColor(0xf7, 0x54, 0x64)};
    return colours[static_cast<std::size_t>(lane) % std::size(colours)];
}

// 選取的提交，依清單順序（新的在前）/ The selected commits in list order, newest first.
QStringList selectedHashes(const QTreeWidget* list) {
    QList<QPair<int, QString>> rows;
    for (QTreeWidgetItem* item : list->selectedItems()) {
        rows.append({list->indexOfTopLevelItem(item), item->data(kSubjectColumn, kHashRole).toString()});
    }
    std::sort(rows.begin(), rows.end());
    QStringList hashes;
    for (const auto& row : rows) {
        hashes.append(row.second);
    }
    return hashes;
}

// PyCharm 的互動式變基捷徑：從某個提交開始，或把選取的提交 squash、drop
// PyCharm's interactive rebase shortcuts: start from a commit, or squash or drop the selected commits.
void addRebaseActions(QMenu& menu, GitRebaseFlow* rebase, const QString& hash, const QStringList& selection) {
    menu.addSeparator();
    menu.addAction(GitLogPanel::tr("Interactively Rebase from Here…"), rebase,
                   [rebase, hash] { rebase->rebaseCommits({hash}, RebaseAction::Pick); });
    const QStringList chosen = selection.contains(hash) ? selection : QStringList{hash};
    auto* squash = menu.addAction(GitLogPanel::tr("Squash Commits…"), rebase,
                                  [rebase, chosen] { rebase->rebaseCommits(chosen, RebaseAction::Squash); });
    squash->setEnabled(chosen.size() > 1);
    menu.addAction(GitLogPanel::tr("Drop Commits"), rebase, [rebase, chosen] { rebase->rebaseCommits(chosen, RebaseAction::Drop); });
}

/// 第一欄：先畫分支線與提交點，再畫標籤與提交訊息 / The first column: lanes and the node, then refs and the subject.
class GraphDelegate : public QStyledItemDelegate {
public:
    GraphDelegate(const GitLogPanel* panel, QObject* parent) : QStyledItemDelegate(parent), panel_(panel) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int row = index.data(kRowRole).toInt();
        if (index.column() != kSubjectColumn || row < 0 || row >= panel_->graphRows().size()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem plain = option;
        initStyleOption(&plain, index);
        plain.text.clear();
        QApplication::style()->drawControl(QStyle::CE_ItemViewItem, &plain, painter, plain.widget);
        const GraphRow& graph = panel_->graphRows()[row];
        const int laneWidth = scaled(kLaneDesignWidth);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        paintLanes(painter, option.rect, graph, laneWidth);
        int x = option.rect.left() + (graph.width + 1) * laneWidth;
        x = paintRefs(painter, option, panel_->commits()[row].refs, x);
        painter->setPen(option.palette.color(option.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text));
        const QRect textRect(x, option.rect.top(), option.rect.right() - x, option.rect.height());
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                          option.fontMetrics.elidedText(index.data().toString(), Qt::ElideRight, textRect.width()));
        painter->restore();
    }

private:
    static void paintLanes(QPainter* painter, const QRect& rect, const GraphRow& graph, int laneWidth) {
        const auto centre = [&rect, laneWidth](int lane) { return rect.left() + lane * laneWidth + laneWidth / 2.0; };
        const double top = rect.top();
        const double middle = rect.center().y() + 0.5;
        const double bottom = rect.bottom() + 1;
        const auto line = [painter](double x1, double y1, double x2, double y2, int lane) {
            painter->setPen(QPen(laneColour(lane), 1.6));
            QPainterPath path(QPointF(x1, y1));
            path.cubicTo(x1, (y1 + y2) / 2, x2, (y1 + y2) / 2, x2, y2);
            painter->drawPath(path);
        };
        for (const GraphEdge& edge : graph.upper) {
            line(centre(edge.from), top, centre(edge.to), middle, edge.to);
        }
        for (const GraphEdge& edge : graph.lower) {
            line(centre(edge.from), middle, centre(edge.to), bottom, edge.from == graph.lane ? edge.to : edge.from);
        }
        const double node = scaled(kNodeDesignSize);
        painter->setPen(Qt::NoPen);
        painter->setBrush(laneColour(graph.lane));
        painter->drawEllipse(QPointF(centre(graph.lane), middle), node / 2, node / 2);
    }

    static int paintRefs(QPainter* painter, const QStyleOptionViewItem& option, const QStringList& refs, int x) {
        for (const QString& fullRef : refs) {
            // 很長的分支名稱縮短，提交訊息才看得到 / Long branch names are shortened so the subject stays visible.
            const QString ref = option.fontMetrics.elidedText(fullRef, Qt::ElideMiddle, scaled(kRefMaxDesignWidth));
            const int padding = scaled(kRefPadding);
            const int inset = scaled(kRefDesignInset);
            const int radius = scaled(kRefDesignRadius);
            const int width = option.fontMetrics.horizontalAdvance(ref) + 2 * padding;
            const QRect box(x, option.rect.top() + inset, width, option.rect.height() - 2 * inset);
            painter->setPen(Qt::NoPen);
            painter->setBrush(currentTheme().accent.darker(ref.startsWith(QStringLiteral("tag:")) ? kTagDarker : kBranchDarker));
            painter->drawRoundedRect(box, radius, radius);
            painter->setPen(Qt::white);
            painter->drawText(box, Qt::AlignCenter, ref);
            x += width + padding;
        }
        return x;
    }

    const GitLogPanel* panel_;
};

}  // namespace

GitLogPanel::GitLogPanel(GitRepository* repository, GitExtras* extras, QWidget* parent)
    : QWidget(parent), repository_(repository), extras_(extras), filterTimer_(new QTimer(this)), detailsTimer_(new QTimer(this)) {
    buildUi();
    filterTimer_->setSingleShot(true);
    filterTimer_->setInterval(kFilterDelayMs);
    connect(filterTimer_, &QTimer::timeout, this, &GitLogPanel::reload);
    detailsTimer_->setSingleShot(true);
    detailsTimer_->setInterval(kDetailsDelayMs);
    connect(detailsTimer_, &QTimer::timeout, this, [this] { showDetails(list_->currentItem()); });
    connect(repository_, &GitRepository::rootChanged, this, [this] {
        loadBranchesDone_ = false;
        reload();
    });
    connect(repository_, &GitRepository::headChanged, this, &GitLogPanel::reload);
}

void GitLogPanel::buildUi() {
    branch_ = new QComboBox(this);
    text_ = new QLineEdit(this);
    author_ = new QLineEdit(this);
    path_ = new QLineEdit(this);
    text_->setPlaceholderText(tr("Text or hash"));
    author_->setPlaceholderText(tr("Author"));
    path_->setPlaceholderText(tr("Paths"));
    auto* refresh = new QToolButton(this);
    refresh->setText(tr("Refresh"));
    showIconOnly(refresh, IconId::Refresh);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(scaled(kBarDesignMarginX), scaled(kBarDesignMarginY), scaled(kBarDesignMarginX),
                            scaled(kBarDesignMarginY));
    bar->setSpacing(toolBarSpacing());
    bar->addWidget(text_, 2);
    bar->addWidget(branch_, 1);
    bar->addWidget(author_, 1);
    bar->addWidget(path_, 1);
    bar->addWidget(refresh);
    list_ = new QTreeWidget(this);
    list_->setObjectName("gitLogCommits");
    list_->installEventFilter(this);
    list_->setHeaderLabels({tr("Subject"), tr("Author"), tr("Date"), tr("Hash")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    // 可多選，Squash Commits… 與 Drop Commits 才能作用在幾個提交上
    // Several rows can be selected, so Squash Commits… and Drop Commits can act on several commits.
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setItemDelegate(new GraphDelegate(this, list_));
    list_->header()->setSectionResizeMode(kSubjectColumn, QHeaderView::Stretch);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    details_ = new QPlainTextEdit(this);
    details_->setReadOnly(true);
    files_ = new QListWidget(this);
    files_->installEventFilter(this);
    details_->installEventFilter(this);
    auto* side = new QSplitter(Qt::Vertical, this);
    side->addWidget(files_);
    side->addWidget(details_);
    auto* splitter = new QSplitter(this);
    splitter->addWidget(list_);
    splitter->addWidget(side);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(splitter, 1);
    for (QLineEdit* edit : {text_, author_, path_}) {
        connect(edit, &QLineEdit::textChanged, filterTimer_, qOverload<>(&QTimer::start));
    }
    connect(branch_, &QComboBox::activated, this, &GitLogPanel::reload);
    connect(refresh, &QToolButton::clicked, this, &GitLogPanel::reload);
    connect(list_, &QTreeWidget::currentItemChanged, this, &GitLogPanel::scheduleDetails);
    connect(list_, &QWidget::customContextMenuRequested, this, &GitLogPanel::showContextMenu);
    connect(list_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (value == list_->verticalScrollBar()->maximum() && !loading_ && !exhausted_) {
            loadPage();
        }
    });
    activateOnReturn(files_);
    connect(files_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        const QString hash = hashAt(list_->currentItem());
        if (!hash.isEmpty()) {
            if (item->data(kPathRole).isValid()) {
                extras_->showCommitDiff(hash, item->data(kPathRole).toString(), item->data(kOldPathRole).toString());
            } else {
                extras_->showAffectedFiles(hash);
            }
        }
    });
}

void GitLogPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (stale_) {
        reload();
    }
}

void GitLogPanel::reload() {
    // 沒顯示時只標記過期，真正顯示時才讀 / While hidden, only mark it stale; read when it is shown.
    if (!isVisible() || !repository_->isValid()) {
        stale_ = true;
        return;
    }
    stale_ = false;
    ++generation_;
    commits_.clear();
    rows_.clear();
    lanes_.clear();
    exhausted_ = false;
    loading_ = false;
    list_->clear();
    files_->clear();
    details_->clear();
    if (!loadBranchesDone_) {
        loadBranches();
    }
    loadPage();
}

void GitLogPanel::loadBranches() {
    loadBranchesDone_ = true;
    repository_->run({QStringLiteral("branch"), QStringLiteral("-a"), QStringLiteral("--format=%(refname:short)")},
                     GitRepository::Lane::Read, this, [this](bool ok, const QByteArray& output, const QString&) {
                         const QString current = branch_->currentData().toString();
                         branch_->clear();
                         branch_->addItem(tr("All branches"), kAllBranches);
                         branch_->addItem(QStringLiteral("HEAD"), QStringLiteral("HEAD"));
                         if (ok) {
                             for (const QString& name : QString::fromUtf8(output).split(u'\n', Qt::SkipEmptyParts)) {
                                 branch_->addItem(name.trimmed(), name.trimmed());
                             }
                         }
                         branch_->setCurrentIndex(std::max(0, branch_->findData(current)));
                     });
}

QStringList GitLogPanel::logArguments() const {
    QStringList arguments = {QStringLiteral("-c"), QStringLiteral("core.quotepath=false"), QStringLiteral("log"),
                             QStringLiteral("--date-order"), gitLogFormat(), QStringLiteral("-n"), QString::number(kPageSize),
                             QStringLiteral("--skip=%1").arg(commits_.size())};
    const QString branch = branch_->currentData().toString();
    arguments.append(branch.isEmpty() ? kAllBranches : branch);
    const QString text = text_->text().trimmed();
    if (!text.isEmpty()) {
        arguments << QStringLiteral("-i") << QStringLiteral("--fixed-strings") << QStringLiteral("--grep=") + text;
    }
    if (!author_->text().trimmed().isEmpty()) {
        arguments.append(QStringLiteral("--author=") + author_->text().trimmed());
    }
    if (!path_->text().trimmed().isEmpty()) {
        arguments.append(QStringLiteral("--"));
        arguments.append(QProcess::splitCommand(path_->text().trimmed()));
    }
    return arguments;
}

void GitLogPanel::loadPage() {
    loading_ = true;
    const int generation = generation_;
    struct Page {
        QList<GitLogCommit> commits;
        QList<GraphRow> rows;
        QStringList lanes;
        QString error;
    };
    auto page = std::make_shared<Page>();
    page->lanes = lanes_;
    repository_->runTask(GitRepository::Lane::Read, this, [page, args = logArguments()](const GitContext& ctx) {
        const auto result = runGitWorker(ctx, args);
        if (!result.ok) {
            page->error = result.error;
            return;
        }
        page->commits = parseGitLogRecords(result.data);
        page->rows = layoutGraph(page->commits, page->lanes);
    }, [this, generation, page] {
        if (generation != generation_) {
            return;
        }
        loading_ = false;
        exhausted_ = page->commits.size() < kPageSize;
        if (!page->error.isEmpty()) {
            emit message(page->error);
            return;
        }
        lanes_ = page->lanes;
        rows_.append(page->rows);
        appendCommits(page->commits);
    });
}

void GitLogPanel::appendCommits(const QList<GitLogCommit>& page) {
    const int first = static_cast<int>(commits_.size());
    commits_.append(page);
    QList<QTreeWidgetItem*> items;
    items.reserve(page.size());
    for (qsizetype i = 0; i < page.size(); ++i) {
        const GitLogCommit& commit = page[i];
        auto* item = new QTreeWidgetItem({commit.subject, commit.author,
                                          QLocale().toString(QDateTime::fromSecsSinceEpoch(commit.time), QLocale::ShortFormat),
                                          commit.shortHash});
        item->setData(kSubjectColumn, kHashRole, commit.hash);
        item->setData(kSubjectColumn, kRowRole, first + static_cast<int>(i));
        items.append(item);
    }
    list_->addTopLevelItems(items);
    if (first == 0 && !items.isEmpty()) {
        list_->setCurrentItem(items.first());
    }
}

QString GitLogPanel::hashAt(QTreeWidgetItem* item) const {
    return item != nullptr ? item->data(kSubjectColumn, kHashRole).toString() : QString();
}

void GitLogPanel::scheduleDetails() {
    // 換選取時立刻清掉舊內容並讓排隊中的讀取作廢，停下來之後才讀新的
    // A new selection clears the old details at once and voids any queued read; the new one is read once
    // the selection rests.
    detailsRequest_->fetch_add(1);
    files_->clear();
    details_->clear();
    detailsTimer_->start();
}

void GitLogPanel::showDetails(QTreeWidgetItem* item) {
    const QString hash = hashAt(item);
    const int request = detailsRequest_->fetch_add(1) + 1;
    files_->clear();
    details_->clear();
    if (hash.isEmpty()) {
        return;
    }
    struct Details {
        GitOutput message;
        AffectedFiles files;
    };
    auto details = std::make_shared<Details>();
    // 內容與變更的檔案在同一個工作裡讀；讀取佇列是依序的，所以每一步之前都確認還沒被取代
    // The message and the changed files are read in one task; the read lane is serial, so each step first
    // checks that the request has not been superseded.
    repository_->runTask(GitRepository::Lane::Read, this, [details, hash, request, latest = detailsRequest_](const GitContext& ctx) {
        if (latest->load() != request) {
            return;
        }
        details->message = runGitWorker(ctx, {QStringLiteral("show"), QStringLiteral("-s"),
                                              QStringLiteral("--format=%H%n%an <%ae>%n%ad%n%n%B"), hash});
        if (latest->load() == request) {
            details->files = readAffectedFiles(ctx, hash);
        }
    }, [this, details, hash, request] {
        if (detailsRequest_->load() != request || hashAt(list_->currentItem()) != hash) {
            return;
        }
        if (details->message.ok) {
            details_->setPlainText(QString::fromUtf8(details->message.data));
        }
        const AffectedFiles* files = &details->files;
        files_->clear();
        if (!files->error.isEmpty()) {
            emit message(files->error);
            return;
        }
        for (int i = 0; i < files->labels.size() && i < kFilesPreviewLimit; ++i) {
            auto* item = new QListWidgetItem(files->labels.at(i), files_);
            item->setData(kPathRole, files->paths.at(i));
            item->setData(kOldPathRole, files->oldPaths.at(i));
        }
        if (files->labels.size() > kFilesPreviewLimit) {
            files_->addItem(tr("Show All Affected Files"));
        }
    });
}

bool GitLogPanel::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) {
        return QWidget::eventFilter(watched, event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    const auto chord = key->keyCombination();
    const bool all = chord == (Qt::ALT | Qt::SHIFT | Qt::Key_A);
    const bool branch = watched == list_ && chord == (Qt::CTRL | Qt::ALT | Qt::Key_N);
    const bool reword = watched == list_ &&
        (chord == QKeyCombination(Qt::Key_F2) || chord == (Qt::SHIFT | Qt::Key_F6));
    if (!all && !branch && !reword) {
        return QWidget::eventFilter(watched, event);
    }
    event->accept();
    const auto hash = hashAt(list_->currentItem());
    if (event->type() == QEvent::KeyPress && !hash.isEmpty() && !key->isAutoRepeat()) {
        if (all) {
            extras_->showAffectedFiles(hash);
        } else if (branch) {
            createBranchAt(hash);
        } else {
            rewordCommit(hash);
        }
    }
    return true;
}

void GitLogPanel::rewordCommit(const QString& hash) {
    const auto expected = repository_->checkpoint();
    // 較早的提交以互動式變基改訊息 / An earlier commit is reworded through an interactive rebase.
    if (hash != expected.head && expected.operation == GitOperation::None) {
        if (auto* rebase = GitRebaseFlow::find(repository_)) {
            rebase->rewordCommit(hash);
            return;
        }
    }
    if (hash != expected.head || expected.operation != GitOperation::None) {
        emit message(tr("Only the current HEAD commit can be reworded here."));
        return;
    }
    repository_->run({"show", "-s", "--format=%B", hash}, GitRepository::Lane::Read, this,
                     [this, expected, hash](bool ok, const QByteArray& output, const QString& error) {
        if (!ok || repository_->checkpoint() != expected) {
            emit message(error);
            return;
        }
        const auto previous = QString::fromUtf8(output).trimmed();
        const auto text = QInputDialog::getMultiLineText(this, tr("Reword Commit"),
            tr("Replace the message for %1 and rewrite its commit ID").arg(hash.left(kShortHashDisplay)), previous).trimmed();
        if (text.isEmpty() || text == previous || repository_->checkpoint() != expected) {
            return;
        }
        const GitCommitRequest request{hash, expected.branch, {}, text, true};
        auto result = std::make_shared<GitCommitResult>();
        repository_->runTask(GitRepository::Lane::Write, this, [result, request](const GitContext& ctx) {
            *result = applyGitSelection(ctx, request);
        }, [this, result] {
            emit repository_->commandFinished(result->ok, tr("Reword Commit"), result->output);
            repository_->scheduleRefresh();
            reload();
        });
    });
}

void GitLogPanel::showContextMenu(const QPoint& position) {
    QTreeWidgetItem* item = list_->itemAt(position);
    const QString hash = hashAt(item);
    if (hash.isEmpty()) {
        return;
    }
    const QString shortHash = item->text(kHashColumn);
    QMenu menu(this);
    menu.addAction(tr("Show All Affected Files"), this, [this, hash] { extras_->showAffectedFiles(hash); });
    auto* rebase = GitRebaseFlow::find(repository_);
    auto* reword = menu.addAction(tr("Reword Commit"), this, [this, hash] { rewordCommit(hash); });
    reword->setEnabled(hash == repository_->status().headOid || rebase != nullptr);
    menu.addAction(tr("Copy Revision Number"), this, [hash] { QGuiApplication::clipboard()->setText(hash); });
    menu.addSeparator();
    menu.addAction(tr("Checkout Revision '%1'").arg(shortHash), this, [this, hash] {
        runOnCommit(tr("Checkout"), {QStringLiteral("checkout"), hash});
    });
    menu.addAction(tr("New Branch…"), this, [this, hash] { createBranchAt(hash); });
    menu.addAction(tr("Cherry-Pick"), this, [this, hash] { runOnCommit(tr("Cherry-Pick"), {QStringLiteral("cherry-pick"), hash}); });
    menu.addAction(tr("Revert Commit"), this, [this, hash] {
        runOnCommit(tr("Revert Commit"), {QStringLiteral("revert"), QStringLiteral("--no-edit"), hash});
    });
    QMenu* reset = menu.addMenu(tr("Reset Current Branch to Here"));
    // 和 PyCharm 的 Reset 對話框一樣提供 keep：保留未提交的修改，會衝突時 git 拒絕而不是覆蓋
    // Keep is offered as in PyCharm's Reset dialog: uncommitted changes stay, and git refuses rather than overwrite them.
    for (const QString& mode : {QStringLiteral("soft"), QStringLiteral("mixed"), QStringLiteral("keep"), QStringLiteral("hard")}) {
        reset->addAction(mode, this, [this, hash, mode] { resetTo(hash, mode); });
    }
    if (rebase != nullptr) {
        addRebaseActions(menu, rebase, hash, selectedHashes(list_));
    }
    connect(repository_, &GitRepository::rootChanged, &menu, &QMenu::close);
    menu.exec(list_->viewport()->mapToGlobal(position));
}

void GitLogPanel::runOnCommit(const QString& title, const QStringList& arguments) {
    if (!extras_->prepareWrite(this, [this, title, arguments, hash = hashAt(list_->currentItem())] {
            if (hash == hashAt(list_->currentItem())) {
                runOnCommit(title, arguments);
            }
        })) {
        return;
    }
    repository_->runCommand(title, arguments, {}, [guard = QPointer(this)](bool) {
        if (guard) {
            guard->reload();
        }
    });
}

void GitLogPanel::createBranchAt(const QString& hash) {
    const auto expected = repository_->checkpoint();
    const QString name = QInputDialog::getText(this, tr("New Branch"), tr("Branch name:")).trimmed();
    if (!name.isEmpty() && expected == repository_->checkpoint()) {
        runOnCommit(tr("New Branch"), {QStringLiteral("checkout"), QStringLiteral("-b"), name, hash});
    }
}

void GitLogPanel::resetTo(const QString& hash, const QString& mode) {
    // hard 會丟掉未提交的修改，先問清楚 / hard throws away uncommitted changes, so ask first.
    // hard 的訊息只有 %1；多給的引數會讓 QString::arg 發出警告 / The hard message has only %1; an extra argument makes arg() warn.
    const QString shortHash = hash.left(kShortHashDisplay);
    const QString warning = mode == QStringLiteral("hard")
                                ? tr("Reset the current branch to %1 with --hard?\nUncommitted changes will be lost.").arg(shortHash)
                                : tr("Reset the current branch to %1 with --%2?").arg(shortHash, mode);
    if (QMessageBox::question(this, tr("Reset"), warning) != QMessageBox::Yes) {
        return;
    }
    runOnCommit(tr("Reset"), {QStringLiteral("reset"), QStringLiteral("--") + mode, hash});
}

}  // namespace je
