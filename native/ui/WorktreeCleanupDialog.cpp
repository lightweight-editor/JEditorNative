#include "ui/WorktreeCleanupDialog.h"

#include "core/Checkpoints.h"
#include "core/GitRepository.h"
#include "core/LspTypes.h"
#include "core/WorkerPools.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPointer>
#include <QPromise>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr int kWidth = 860;
constexpr int kHeight = 420;
constexpr int kRowRole = Qt::UserRole;
constexpr int kShortCommit = 8;
constexpr int kBranchWidth = 132;
constexpr int kReasonWidth = 224;
constexpr qsizetype kMaxReason = 160;
enum Column { FolderColumn, BranchColumn, ReasonColumn, SizeColumn };

QThreadPool* cleanupPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

bool isFinished(const WorktreeVerdict& verdict) {
    return verdict.state == WorktreeVerdict::State::Finished;
}

}  // namespace

QString requestText(const BranchRequest& request, Forge forge) {
    const QString name = (forge == Forge::GitLab ? u'!' : u'#') + QString::number(request.number);
    if (request.state != u"OPEN") {
        return request.state != u"MERGED"   ? WorktreeCleanupDialog::tr("%1 closed").arg(name)
               : request.hasLaterCommits ? WorktreeCleanupDialog::tr("%1 merged, but has later commits").arg(name)
                                         : WorktreeCleanupDialog::tr("%1 merged").arg(name);
    }
    const CheckCounts& checks = request.checks;
    return checks.failed > 0    ? WorktreeCleanupDialog::tr("%1 open, checks failed").arg(name)
           : checks.pending > 0 ? WorktreeCleanupDialog::tr("%1 open, checks running").arg(name)
           : checks.passed > 0  ? WorktreeCleanupDialog::tr("%1 open, checks passed").arg(name)
                                : WorktreeCleanupDialog::tr("%1 open").arg(name);
}

bool hasFailedChecks(const BranchRequest& request) {
    return request.state == u"OPEN" && request.checks.failed > 0;
}

WorktreeCleanupDialog::WorktreeCleanupDialog(GitRepository* repository, Options options, QWidget* parent)
    : QDialog(parent), repository_(repository), worktrees_(std::move(options.worktrees)), client_(std::move(options.client)),
      cancelled_(std::make_shared<std::atomic_bool>(false)), status_(new QLabel(this)),
      list_(new QTreeWidget(this)), branches_(new QCheckBox(tr("Also delete their branches"), this)),
      refresh_(new QPushButton(tr("Refresh"), this)), remove_(new QPushButton(this)) {
    setObjectName(QStringLiteral("worktreeCleanupDialog"));
    setWindowTitle(tr("Clean Up Worktrees"));
    resize(scaled(kWidth), scaled(kHeight));
    status_->setObjectName(QStringLiteral("cleanupStatus"));
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    list_->setObjectName(QStringLiteral("cleanupList"));
    list_->setHeaderLabels({tr("Folder"), tr("Branch"), tr("State"), tr("Size")});
    list_->setTextElideMode(Qt::ElideLeft);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(FolderColumn, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(BranchColumn, QHeaderView::Interactive);
    list_->header()->setSectionResizeMode(ReasonColumn, QHeaderView::Interactive);
    list_->setColumnWidth(BranchColumn, scaled(kBranchWidth));
    list_->setColumnWidth(ReasonColumn, scaled(kReasonWidth));
    branches_->setObjectName(QStringLiteral("cleanupBranches"));
    branches_->setChecked(true);
    refresh_->setObjectName(QStringLiteral("cleanupRefresh"));
    refresh_->setAutoDefault(false);
    remove_->setObjectName(QStringLiteral("cleanupRemove"));
    remove_->setAutoDefault(false);
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* footer = new QHBoxLayout;
    footer->addWidget(branches_);
    footer->addStretch(1);
    footer->addWidget(refresh_);
    footer->addWidget(remove_);
    footer->addWidget(close);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(status_);
    layout->addWidget(list_, 1);
    layout->addLayout(footer);
    connect(refresh_, &QPushButton::clicked, this, &WorktreeCleanupDialog::refresh);
    connect(remove_, &QPushButton::clicked, this, &WorktreeCleanupDialog::removeChecked);
    connect(list_, &QTreeWidget::itemChanged, this, &WorktreeCleanupDialog::updateButton);
    connect(repository_, &GitRepository::rootChanged, this, &QDialog::reject);
    read();
    updateButton();
}

WorktreeCleanupDialog::~WorktreeCleanupDialog() {
    cancelled_->store(true);
}

void WorktreeCleanupDialog::refresh() {
    if (reading_ || removing_) {
        return;
    }
    reading_ = true;
    refreshed_ = true;
    list_->clear();
    rows_.clear();
    status_->setText(tr("Looking at each worktree…"));
    updateButton();
    repository_->run(worktreeListArguments(), GitRepository::Lane::Read, this, [this](bool ok, const QByteArray& output, const QString& error) {
        if (!ok) {
            reading_ = false;
            status_->setText(error.isEmpty() ? tr("Could not be read") : error);
            updateButton();
            return;
        }
        worktrees_ = parseWorktrees(output);
        read();
    });
}

void WorktreeCleanupDialog::read() {
    status_->setText(tr("Looking at each worktree…"));
    auto* watcher = new QFutureWatcher<Row>(this);
    connect(watcher, &QFutureWatcherBase::resultReadyAt, this, [this, watcher](int index) { addRow(watcher->resultAt(index)); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        reading_ = false;
        const bool some = std::any_of(rows_.cbegin(), rows_.cend(), [](const Row& row) { return isFinished(row.verdict); });
        status_->setText(some && refreshed_ ? tr("Review the refreshed list and select the worktrees to remove.")
                         : some ? tr("The work of the worktrees with a check box is merged, and nothing in them is uncommitted. One that has files found nowhere else is not ticked: look at them first.")
                                : tr("No worktree is finished: the work of each one is not merged yet, or something in it is not committed."));
        updateButton();
    });
    const QString mainPath = worktrees_.isEmpty() ? QString() : worktrees_.constFirst().path;
    watcher->setFuture(QtConcurrent::run(cleanupPool(), [worktrees = worktrees_, mainPath, open = repository_->root(), cancelled = cancelled_, fixed = client_](QPromise<Row>& promise) {
        GitContext git = checkpointContext(mainPath);
        git.cancelled = cancelled;
        const std::optional<RequestClient> client = fixed ? fixed : findRequestClient(git);
        const QStringList inUse = activeWorktreeFolders(open);
        for (const GitWorktree& worktree : worktrees) {
            if (cancelled->load() || promise.isCanceled()) {
                return;
            }
            if (worktree.main || worktree.bare || worktree.missing) {
                continue;
            }
            git = checkpointContext(worktree.path);
            git.cancelled = cancelled;
            Row row{worktree, client && !worktree.branch.isEmpty() ? readBranchRequest(*client, git, worktree.branch) : std::nullopt, client ? client->forge : Forge::GitHub, {}};
            row.verdict = judgeWorktree(git, worktree, mainPath, row.request, inUse);
            promise.addResult(row);
        }
    }));
}

QString WorktreeCleanupDialog::reason(const Row& row) const {
    using State = WorktreeVerdict::State;
    switch (row.verdict.state) {
    case State::Finished: return row.verdict.base.isEmpty() ? requestText(*row.request, row.forge) : tr("In %1 already").arg(row.verdict.base);
    case State::InUse: return tr("In use by an editor or agent");
    case State::Locked: return tr("Locked");
    case State::Detached: return tr("On no branch");
    case State::Changed: return tr("Has changes that are not committed");
    case State::Untouched: return tr("Nothing was committed on it yet");
    case State::MoreCommits:
    case State::NotMerged: return row.request ? requestText(*row.request, row.forge) : tr("Not merged");
    case State::Unreadable: break;
    }
    return tr("Could not be read");
}

void WorktreeCleanupDialog::addRow(const Row& row) {
    const bool finished = isFinished(row.verdict);
    auto* item = new QTreeWidgetItem({QDir::toNativeSeparators(row.worktree.path), row.worktree.branch, reason(row), finished ? QLocale().formattedDataSize(row.verdict.bytes) : QString()});
    item->setData(FolderColumn, kRowRole, rows_.size());
    item->setToolTip(FolderColumn, Qt::convertFromPlainText(item->text(FolderColumn)));
    item->setToolTip(BranchColumn, Qt::convertFromPlainText(row.worktree.branch));
    item->setToolTip(ReasonColumn, Qt::convertFromPlainText(row.verdict.error.isEmpty() ? item->text(ReasonColumn) : row.verdict.error));
    item->setTextAlignment(SizeColumn, Qt::AlignRight | Qt::AlignVCenter);
    rows_.append(row);
    if (!finished) {
        item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
        for (int column = 0; column < list_->columnCount(); ++column) {
            item->setForeground(column, currentTheme().mutedForeground);
        }
        list_->addTopLevelItem(item);
        return;
    }
    for (const QString& path : row.verdict.onlyHere) {
        auto* file = new QTreeWidgetItem(item, {path, {}, tr("Ignored by Git, only here")});
        file->setFlags(Qt::ItemIsEnabled);
        file->setToolTip(FolderColumn, Qt::convertFromPlainText(QDir(row.worktree.path).filePath(path)));
    }
    // 有別處沒有的檔案時不預先勾，免得沒看就刪掉 / Not ticked when it has files found nowhere else, so that they are not deleted unseen.
    item->setCheckState(FolderColumn, !refreshed_ && row.verdict.onlyHere.isEmpty() ? Qt::Checked : Qt::Unchecked);
    const auto isBefore = [this](int at) { return at < list_->topLevelItemCount() && isFinished(rows_.at(list_->topLevelItem(at)->data(FolderColumn, kRowRole).toInt()).verdict); };
    int at = 0;
    while (isBefore(at)) {
        ++at;
    }
    list_->insertTopLevelItem(at, item);
    item->setExpanded(true);
}

QList<WorktreeCleanupDialog::Row> WorktreeCleanupDialog::checked() const {
    QList<Row> rows;
    for (int at = 0; at < list_->topLevelItemCount(); ++at) {
        const QTreeWidgetItem* item = list_->topLevelItem(at);
        const Row& row = rows_.at(item->data(FolderColumn, kRowRole).toInt());
        if ((item->flags() & Qt::ItemIsUserCheckable) && isFinished(row.verdict) && item->checkState(FolderColumn) == Qt::Checked) {
            rows.append(row);
        }
    }
    return rows;
}

void WorktreeCleanupDialog::updateButton() {
    const QList<Row> rows = checked();
    qint64 bytes = 0;
    for (const Row& row : rows) {
        bytes += row.verdict.bytes;
    }
    remove_->setText(rows.isEmpty() ? tr("Remove") : tr("Remove %n Worktree(s), %1", nullptr, static_cast<int>(rows.size())).arg(QLocale().formattedDataSize(bytes)));
    remove_->setEnabled(!rows.isEmpty() && !reading_ && !removing_);
    refresh_->setEnabled(!reading_ && !removing_);
    list_->setEnabled(!removing_);
    branches_->setEnabled(!removing_);
}

void WorktreeCleanupDialog::removeRows(const GitContext& git, const QList<Row>& rows, bool branches, Result& result) {
    for (const Row& row : rows) {
        const QString folder = QDir::toNativeSeparators(row.worktree.path);
        QString error = removeWorktree(git, row.worktree, false, &row.verdict);
        if (error.isEmpty()) {
            result.gone.insert(pathKey(row.worktree.path));
            result.bytes += row.verdict.bytes;
            result.log.append(tr("Removed the worktree %1").arg(folder));
            error = branches ? deleteFinishedBranch(git, row.worktree.branch, row.worktree.head) : QString();
            if (branches && error.isEmpty()) {
                // 留下提交編號，要的話還接得回來 / The commit's id is kept so that the branch can be made again.
                result.log.append(tr("Deleted the branch %1 (was %2)").arg(row.worktree.branch, row.worktree.head.left(kShortCommit)));
            }
        }
        if (!error.isEmpty()) {
            const auto key = pathKey(row.worktree.path);
            if (result.gone.contains(key)) {
                result.keptBranches.append(row.worktree.branch);
            } else {
                result.kept.insert(key, error);
            }
            result.failed.append(tr("%1: %2").arg(folder, error));
        }
    }
}

void WorktreeCleanupDialog::removeChecked() {
    const QList<Row> rows = checked();
    if (rows.isEmpty() || removing_ || reading_) {
        return;
    }
    removing_ = true;
    updateButton();
    status_->setText(tr("Removing…"));
    auto result = std::make_shared<Result>();
    // 對話框關掉也要做完，才不會停在一半 / It finishes even when the dialog is closed, so that nothing is left half done.
    repository_->runTask(GitRepository::Lane::Write, repository_, [rows, result, branches = branches_->isChecked()](const GitContext& git) { removeRows(git, rows, branches, *result); },
                         [guard = QPointer(this), repository = repository_, result] {
        for (const QString& line : std::as_const(result->log)) {
            emit repository->log(line);
        }
        repository->scheduleRefresh();
        if (!result->failed.isEmpty()) {
            emit repository->commandFinished(false, tr("Clean Up Worktrees"), result->failed.join(u'\n'));
        }
        if (guard) {
            guard->showResult(*result);
        }
    });
}

void WorktreeCleanupDialog::updateRows(const Result& result) {
    const QSignalBlocker quiet(list_);
    for (int at = list_->topLevelItemCount() - 1; at >= 0; --at) {
        auto* item = list_->topLevelItem(at);
        const auto& row = rows_.at(item->data(FolderColumn, kRowRole).toInt());
        const auto key = pathKey(row.worktree.path);
        if (result.gone.contains(key)) {
            delete list_->takeTopLevelItem(at);
        } else if (result.kept.contains(key)) {
            // 舊清單的勾選不再代表現在的內容。重查後才能重新選擇。
            // An old tick no longer covers what is here. Let the user select again after a fresh check.
            const auto error = result.kept.value(key);
            item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
            item->setData(FolderColumn, Qt::CheckStateRole, QVariant());
            item->setText(ReasonColumn, error.simplified());
            item->setToolTip(ReasonColumn, Qt::convertFromPlainText(error));
            item->setText(SizeColumn, {});
            qDeleteAll(item->takeChildren());
        }
    }
}

void WorktreeCleanupDialog::showResult(const Result& result) {
    removing_ = false;
    updateRows(result);
    QStringList lines;
    if (!result.gone.isEmpty()) {
        lines.append(tr("Removed %n worktree(s), which freed %1.", nullptr, static_cast<int>(result.gone.size())).arg(QLocale().formattedDataSize(result.bytes)));
    }
    if (!result.kept.isEmpty()) {
        const QString reason = result.kept.size() == 1 ? result.kept.constBegin().value().simplified() : QString();
        lines.append(!reason.isEmpty() && reason.size() <= kMaxReason
                         ? tr("Not removed:") + u' ' + reason
                         : tr("Some worktrees were kept. Check the State column and refresh the list."));
    }
    if (!result.keptBranches.isEmpty()) {
        lines.append(tr("Branches kept: %1").arg(result.keptBranches.join(QStringLiteral(", "))));
    }
    status_->setText(lines.join(u'\n'));
    updateButton();
    emit removed();
}

}  // namespace je
