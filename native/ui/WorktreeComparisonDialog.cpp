#include "ui/WorktreeComparisonDialog.h"

#include "core/WorkerPools.h"
#include "ui/DiffView.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSplitter>
#include <QTextDocument>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

namespace je {

namespace {

constexpr int kWidth = 1100;
constexpr int kHeight = 720;
constexpr int kShortCommit = 8;
using Kind = WorktreeContent::Kind;

QThreadPool* comparisonPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

QString nameOf(const GitWorktree& tree) {
    return tree.branch.isEmpty() ? tree.head.left(kShortCommit) : tree.branch;
}

QString choiceLabel(const GitWorktree& tree) {
    return nameOf(tree) + QStringLiteral(" — ") + QDir::toNativeSeparators(tree.path);
}

QString changeLabel(const std::optional<TreeChange>& change) {
    if (!change) {
        return {};
    }
    using Change = TreeChange::Kind;
    switch (change->kind) {
    case Change::Added:
        return WorktreeComparisonDialog::tr("Added");
    case Change::Deleted:
        return WorktreeComparisonDialog::tr("Deleted");
    case Change::Renamed:
        return change->oldPath + QStringLiteral(" → ") + change->path;
    case Change::Modified:
        return change->oldMode == change->newMode ? WorktreeComparisonDialog::tr("Modified")
                                                 : QString::fromLatin1(change->oldMode) + QStringLiteral(" → ") + QString::fromLatin1(change->newMode);
    }
    return {};
}

QString contentLabel(Kind kind) {
    switch (kind) {
    case Kind::Text:
        return WorktreeComparisonDialog::tr("Text");
    case Kind::Empty:
        return WorktreeComparisonDialog::tr("Empty file");
    case Kind::Deleted:
        return WorktreeComparisonDialog::tr("Deleted");
    case Kind::Binary:
        return WorktreeComparisonDialog::tr("Binary file");
    case Kind::Link:
        return WorktreeComparisonDialog::tr("Symbolic link");
    case Kind::Submodule:
        return WorktreeComparisonDialog::tr("Submodule");
    case Kind::TooLarge:
        return WorktreeComparisonDialog::tr("Too large to preview");
    case Kind::Unavailable:
        return WorktreeComparisonDialog::tr("Snapshot unavailable. Refresh to try again.");
    }
    return {};
}

QString title(const GitWorktree& source, const TreeChange& change, Kind kind) {
    QString text = nameOf(source) + QStringLiteral(" — ") + change.path;
    if (kind != Kind::Text) {
        text += QStringLiteral(" (%1)").arg(contentLabel(kind));
    }
    return text;
}

bool previewable(Kind kind) {
    return kind == Kind::Text || kind == Kind::Deleted || kind == Kind::Empty;
}

}  // namespace

WorktreeComparisonDialog::WorktreeComparisonDialog(QWidget* parent, const GitWorktree& first, const QList<GitWorktree>& worktrees, const QString& checkpoints)
    : QDialog(parent), first_(first.path), checkpoints_(checkpoints), firstLabel_(new QLabel(this)), second_(new QComboBox(this)), status_(new QLabel(this)),
      files_(new QTreeWidget(this)), preview_(new QVBoxLayout), message_(new QLabel(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Compare Worktrees"));
    resize(scaled(kWidth), scaled(kHeight));
    auto* layout = new QVBoxLayout(this);
    auto* choices = new QHBoxLayout;
    firstLabel_->setTextFormat(Qt::PlainText);
    firstLabel_->setText(tr("A: %1").arg(nameOf(first)));
    firstLabel_->setToolTip(Qt::convertFromPlainText(first.path));
    choices->addWidget(firstLabel_);
    choices->addWidget(new QLabel(tr("B:"), this));
    for (const auto& tree : worktrees) {
        if (tree.path != first.path && !tree.bare && !tree.missing) {
            second_->addItem(choiceLabel(tree), tree.path);
        }
    }
    second_->setPlaceholderText(tr("Choose another worktree…"));
    second_->setCurrentIndex(second_->count() == 1 ? 0 : -1);
    choices->addWidget(second_, 1);
    auto* reload = new QPushButton(tr("Refresh"), this);
    reload->setAutoDefault(false);
    choices->addWidget(reload);
    layout->addLayout(choices);
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    layOutFiles(layout);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(reload, &QPushButton::clicked, this, &WorktreeComparisonDialog::refresh);
    connect(second_, &QComboBox::currentIndexChanged, this, &WorktreeComparisonDialog::refresh);
    connect(files_, &QTreeWidget::currentItemChanged, this, &WorktreeComparisonDialog::preview);
    refresh();
}

void WorktreeComparisonDialog::layOutFiles(QVBoxLayout* layout) {
    auto* splitter = new QSplitter(Qt::Vertical, this);
    files_->setObjectName(QStringLiteral("worktreeComparisonFiles"));
    files_->setUniformRowHeights(true);
    files_->setHeaderLabels({tr("File"), tr("A"), tr("B"), tr("Result")});
    files_->header()->setSectionResizeMode(QHeaderView::Stretch);
    splitter->addWidget(files_);
    auto* area = new QWidget(splitter);
    area->setLayout(preview_);
    preview_->setContentsMargins(0, 0, 0, 0);
    message_->setAlignment(Qt::AlignCenter);
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    preview_->addWidget(message_);
    splitter->addWidget(area);
    splitter->setStretchFactor(1, 1);
    layout->addWidget(splitter, 1);
}

WorktreeComparisonDialog::~WorktreeComparisonDialog() {
    if (cancelled_) {
        cancelled_->store(true);
    }
}

void WorktreeComparisonDialog::clearPreview() {
    if (cancelled_) {
        cancelled_->store(true);
    }
    delete std::exchange(diff_, nullptr);
    message_->clear();
    message_->show();
}

void WorktreeComparisonDialog::refresh() {
    files_->clear();
    clearPreview();
    comparison_ = {};
    if (second_->currentIndex() < 0) {
        status_->clear();
        return;
    }
    status_->setText(tr("Comparing worktrees…"));
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<WorktreeComparison>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token = cancelled_] {
        watcher->deleteLater();
        if (!token->load()) {
            comparison_ = watcher->result();
            fill();
        }
    });
    watcher->setFuture(QtConcurrent::run(comparisonPool(), &compareWorktrees, first_, second_->currentData().toString(), checkpoints_, cancelled_));
}

void WorktreeComparisonDialog::fill() {
    if (!comparison_.error.isEmpty()) {
        status_->setText(comparison_.error);
        return;
    }
    firstLabel_->setText(tr("A: %1").arg(nameOf(comparison_.left.source)));
    second_->setItemText(second_->currentIndex(), choiceLabel(comparison_.right.source));
    QString text = tr("A: %1 · B: %2 · Common ancestor: %3 · %4 · Unsaved edits excluded")
                       .arg(nameOf(comparison_.left.source), nameOf(comparison_.right.source), comparison_.base.left(kShortCommit),
                            comparison_.captured.toString(Qt::ISODate));
    if (comparison_.incomplete) {
        text += u'\n' + tr("Incomplete comparison. Some new files were skipped.");
    }
    status_->setText(text);
    auto* both = new QTreeWidgetItem(files_);
    auto* left = new QTreeWidgetItem(files_);
    auto* right = new QTreeWidgetItem(files_);
    for (qsizetype i = 0; i < comparison_.rows.size(); ++i) {
        const auto& row = comparison_.rows.at(i);
        auto* group = row.left && row.right ? both : row.left ? left : right;
        const auto& change = row.left ? *row.left : *row.right;
        const auto result = row.sameResult() ? tr("Same result") : group == both ? tr("Different") : QString();
        auto* item = new QTreeWidgetItem(group, {change.path, changeLabel(row.left), changeLabel(row.right), result});
        item->setData(0, Qt::UserRole, i);
        for (int column = 0; column < item->columnCount(); ++column) {
            item->setToolTip(column, Qt::convertFromPlainText(item->text(column)));
        }
    }
    both->setText(0, tr("Changed in both (%1)").arg(both->childCount()));
    left->setText(0, tr("Only A (%1)").arg(left->childCount()));
    right->setText(0, tr("Only B (%1)").arg(right->childCount()));
    files_->expandAll();
    message_->setText(both->childCount() ? tr("Select a file changed in both worktrees to compare it.") : tr("No files changed in both worktrees."));
}

void WorktreeComparisonDialog::preview(QTreeWidgetItem* item) {
    clearPreview();
    if (!item || !item->parent()) {
        return;
    }
    const auto row = comparison_.rows.at(item->data(0, Qt::UserRole).toLongLong());
    if (!row.left || !row.right) {
        message_->setText(tr("Select a file changed in both worktrees to compare it."));
        return;
    }
    message_->setText(tr("Reading…"));
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    using Contents = std::pair<WorktreeContent, WorktreeContent>;
    auto* watcher = new QFutureWatcher<Contents>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, row, token = cancelled_] {
        watcher->deleteLater();
        if (!token->load()) {
            const auto data = watcher->result();
            showContents(row, data.first, data.second);
        }
    });
    watcher->setFuture(QtConcurrent::run(comparisonPool(), [row, left = comparison_.left, right = comparison_.right, token = cancelled_]() mutable {
        left.store.git.cancelled = token;
        right.store.git.cancelled = token;
        return Contents{worktreeContent(left, *row.left), worktreeContent(right, *row.right)};
    }));
}

void WorktreeComparisonDialog::showContents(const WorktreePair& row, const WorktreeContent& left, const WorktreeContent& right) {
    const auto a = title(comparison_.left.source, *row.left, left.kind);
    const auto b = title(comparison_.right.source, *row.right, right.kind);
    if (!previewable(left.kind) || !previewable(right.kind) || (left.kind != Kind::Text && right.kind != Kind::Text)) {
        message_->setText(a + u'\n' + b);
        return;
    }
    message_->hide();
    diff_ = new DiffView(this, a, left.text, b, right.text, DiffView::Mode::Revisions);
    preview_->addWidget(diff_);
}

}  // namespace je
