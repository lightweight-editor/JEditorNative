#include "ui/WorktreeComparisonDialog.h"

#include "core/PullRequestFeedback.h"
#include "core/WorkerPools.h"
#include "syntax/PythonInterfaceChanges.h"
#include "ui/DiffView.h"
#include "ui/UiMetrics.h"
#include "ui/WorktreePairs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTextDocument>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

namespace je {

namespace {

constexpr int kWidth = 1100;
constexpr int kHeight = 720;
constexpr int kShortCommit = 8;
constexpr int kSegment = Qt::UserRole + 1;
constexpr int kAction = Qt::UserRole + 2;
constexpr int kNote = Qt::UserRole + 3;
constexpr int kSnippet = Qt::UserRole + 4;
using Result = OverlapSegment::Kind;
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

WorktreeComparisonDialog::WorktreeComparisonDialog(QWidget* parent, const GitWorktree& first, const QList<GitWorktree>& worktrees,
                                                   const QString& checkpoints, bool canCoordinate, const WorktreeComparison* sampled,
                                                   const QString& project, std::function<void(const IntegrationReport&)> publish,
                                                   const IntegrationDraftHooks& draft)
    : QDialog(parent), first_(first.path), checkpoints_(checkpoints), firstLabel_(new QLabel(this)), second_(new QComboBox(this)), status_(new QLabel(this)),
      files_(new QTreeWidget(this)), preview_(new QVBoxLayout), message_(new QLabel(this)), trees_(worktrees), project_(project),
      publish_(std::move(publish)), draft_(draft) {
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
    second_->setCurrentIndex(sampled ? second_->findData(sampled->right.source.path) : second_->count() == 1 ? 0 : -1);
    choices->addWidget(second_, 1);
    auto* reload = new QPushButton(tr("Refresh"), this);
    reload->setAutoDefault(false);
    choices->addWidget(reload);
    layout->addLayout(choices);
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    layOutAnalysis(layout);
    layOutFiles(layout);
    layOutSegment(canCoordinate);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    integrate_ = buttons->addButton(tr("Check Integration…"), QDialogButtonBox::ActionRole);
    integrate_->setVisible(second_->count() > 1);
    connect(integrate_, &QPushButton::clicked, this, &WorktreeComparisonDialog::inspectIntegration);
    review_ = buttons->addButton(tr("Review Coordination…"), QDialogButtonBox::ActionRole);
    review_->setVisible(canCoordinate);
    review_->setEnabled(false);
    connect(review_, &QPushButton::clicked, this, &QDialog::accept);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(reload, &QPushButton::clicked, this, &WorktreeComparisonDialog::refresh);
    connect(second_, &QComboBox::currentIndexChanged, this, &WorktreeComparisonDialog::refresh);
    connect(files_, &QTreeWidget::currentItemChanged, this, &WorktreeComparisonDialog::preview);
    if (sampled) {
        comparison_ = *sampled;
        clearPreview();
        only_->setEnabled(false);
        previous_->setEnabled(false);
        next_->setEnabled(false);
        integrate_->setEnabled(false);
        fill();
    } else {
        refresh();
    }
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

void WorktreeComparisonDialog::done(int result) {
    if (IntegrationDraftDialog::closeUnder(this)) {
        QDialog::done(result);
    }
}

WorktreeComparisonDialog::~WorktreeComparisonDialog() {
    if (analysisToken_) {
        analysisToken_->store(true);
    }
    if (cancelled_) {
        cancelled_->store(true);
    }
}

void WorktreeComparisonDialog::clearPreview() {
    detail_->hide();
    if (cancelled_) {
        cancelled_->store(true);
    }
    delete std::exchange(diff_, nullptr);
    message_->clear();
    message_->show();
}

void WorktreeComparisonDialog::refresh() {
    cancelAnalysis();
    interfaceDraft_ = {};
    interfaces_->setEnabled(false);
    marked_.clear();
    integrate_->setEnabled(false);
    selected_.clear();
    overlaps_.clear();
    analysis_.clear();
    const QSignalBlocker block(only_);
    only_->setChecked(false);
    only_->setEnabled(false);
    previous_->setEnabled(false);
    next_->setEnabled(false);
    review_->setEnabled(false);
    analyze_->setEnabled(false);
    counts_->clear();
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
    } else if (second_->count() > 1) {
        text += u'\n' + tr("Check A or B for each file or segment to verify in a third worktree.");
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
        markSources(item, row);
        for (int column = 0; column < item->columnCount(); ++column) {
            item->setToolTip(column, Qt::convertFromPlainText(item->text(column)));
        }
    }
    both->setText(0, tr("Changed in both (%1)").arg(both->childCount()));
    left->setText(0, tr("Only A (%1)").arg(left->childCount()));
    right->setText(0, tr("Only B (%1)").arg(right->childCount()));
    files_->expandAll();
    interfaces_->setEnabled(!comparison_.rows.isEmpty());
    analyze_->setEnabled(!comparison_.rows.isEmpty());
    counts_->setText(tr("Not analyzed: %1").arg(both->childCount()));
    message_->setText(both->childCount() ? tr("Select a file changed in both worktrees to compare it.") : tr("No files changed in both worktrees."));
}

void WorktreeComparisonDialog::preview(QTreeWidgetItem* item) {
    clearPreview();
    if (!item || !item->parent()) {
        return;
    }
    if (item->data(0, kSegment).isValid()) {
        showSegment(item);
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

namespace {

QString location(const OverlapRange& range) {
    if (!range.count) {
        return range.start ? WorktreeComparisonDialog::tr("After line %1").arg(range.start)
                           : WorktreeComparisonDialog::tr("Before line 1");
    }
    return range.count == 1 ? QString::number(range.start + 1) : QStringLiteral("%1–%2").arg(range.start + 1).arg(range.start + range.count);
}

QString numbered(const QString& label, const OverlapRange& range) {
    QString text = label + QStringLiteral(" · ") + location(range) + u'\n';
    qsizetype start = 0;
    for (int i = 0; i < range.count; ++i) {
        const qsizetype end = range.text.indexOf(u'\n', start);
        text += QString::number(range.start + i + 1) + u'\t' + range.text.mid(start, end < 0 ? -1 : end - start) + u'\n';
        start = end + 1;
    }
    return text;
}

QString segmentLabel(const OverlapSegment& part) {

    if (part.kind == Result::Same) {
        return WorktreeComparisonDialog::tr("Same result");
    }
    if (part.kind == Result::Adjacent) {
        return WorktreeComparisonDialog::tr("Adjacent");
    }
    if (part.kind == Result::Separate) {
        return WorktreeComparisonDialog::tr("Separate");
    }
    if (!part.base.count) {
        return WorktreeComparisonDialog::tr("Same-point insertion");
    }
    if (!part.left.count || !part.right.count) {
        return WorktreeComparisonDialog::tr("Deletion vs. edit");
    }
    return WorktreeComparisonDialog::tr("Overlap");
}

QString fileLabel(const WorktreePair& pair, const OverlapAnalysis& analysis, int overlaps) {

    using Change = TreeChange::Kind;
    if (!pair.left || !pair.right) {
        return analysis.reason;
    }
    const auto& a = *pair.left;
    const auto& b = *pair.right;
    QStringList labels;
    if (pair.sameResult()) {
        labels << WorktreeComparisonDialog::tr("Same result");
    } else if (!analysis.reason.isEmpty()) {
        labels << WorktreeComparisonDialog::tr("Unknown: %1").arg(analysis.reason);
    } else if (overlaps) {
        labels << WorktreeComparisonDialog::tr("Overlaps: %1").arg(overlaps);
    } else if (!analysis.segments.isEmpty()) {
        labels << WorktreeComparisonDialog::tr("Separate");
    }
    if (a.kind == Change::Added && b.kind == Change::Added) {
        labels << WorktreeComparisonDialog::tr("Same-name additions");
    }
    if ((a.kind == Change::Renamed && a.oldBlob != a.newBlob) || (b.kind == Change::Renamed && b.oldBlob != b.newBlob)) {
        labels << WorktreeComparisonDialog::tr("Renamed and edited");
    }
    if ((a.kind == Change::Deleted) != (b.kind == Change::Deleted)) {
        labels << WorktreeComparisonDialog::tr("Deletion vs. edit");
    } else if (a.newMode != b.newMode) {
        labels << WorktreeComparisonDialog::tr("Different modes");
    }
    if (a.path != b.path) {
        labels << WorktreeComparisonDialog::tr("Different paths");
    }
    return labels.join(QStringLiteral(" · "));
}

}  // namespace

void WorktreeComparisonDialog::layOutAnalysis(QVBoxLayout* layout) {
    auto* row = new QHBoxLayout;
    analyze_ = new QPushButton(tr("Analyze Overlaps"), this);
    interfaces_ = new QPushButton(tr("Check Interfaces…"), this);
    interfaces_->setObjectName("checkInterfaces");
    interfaces_->setEnabled(false);
    connect(interfaces_, &QPushButton::clicked, this, &WorktreeComparisonDialog::inspectInterfaces);
    row->addWidget(interfaces_);
    only_ = new QCheckBox(tr("Overlaps only"), this);
    previous_ = new QPushButton(tr("Previous Overlap"), this);
    next_ = new QPushButton(tr("Next Overlap"), this);
    counts_ = new QLabel(this);
    counts_->setWordWrap(true);
    counts_->setTextFormat(Qt::PlainText);
    row->addWidget(analyze_);
    row->addWidget(only_);
    row->addWidget(previous_);
    row->addWidget(next_);
    row->addWidget(counts_, 1);
    layout->addLayout(row);
    connect(analyze_, &QPushButton::clicked, this, &WorktreeComparisonDialog::analyze);
    connect(only_, &QCheckBox::toggled, this, &WorktreeComparisonDialog::filter);
    connect(previous_, &QPushButton::clicked, this, [this] { navigate(-1); });
    connect(next_, &QPushButton::clicked, this, [this] { navigate(1); });
}

void WorktreeComparisonDialog::layOutSegment(bool canCoordinate) {
    detail_ = new QWidget(this);
    preview_->addWidget(detail_);
    auto* layout = new QVBoxLayout(detail_);
    auto* controls = new QHBoxLayout;
    auto* ancestor = new QCheckBox(tr("Show ancestor"), detail_);
    controls->addWidget(ancestor);
    action_ = new QComboBox(detail_);
    action_->addItems({tr("Suggest a solution"), tr("Keep A"), tr("Keep B"), tr("Keep both")});
    note_ = new QLineEdit(detail_);
    note_->setObjectName(QStringLiteral("coordinationNote"));
    note_->setPlaceholderText(tr("Acceptance criteria for this segment"));
    snippets_ = new QCheckBox(tr("Include this snippet"), detail_);
    for (QWidget* control : QList<QWidget*>{action_, note_, snippets_}) {
        controls->addWidget(control);
        control->setVisible(canCoordinate);
    }
    layout->addLayout(controls);
    auto* panes = new QSplitter(detail_);
    left_ = new QPlainTextEdit(panes);
    ancestor_ = new QPlainTextEdit(panes);
    right_ = new QPlainTextEdit(panes);
    for (auto* pane : {left_, ancestor_, right_}) {
        pane->setReadOnly(true);
        pane->setLineWrapMode(QPlainTextEdit::NoWrap);
    }
    ancestor_->hide();
    layout->addWidget(panes);
    connect(ancestor, &QCheckBox::toggled, ancestor_, &QWidget::setVisible);
    connect(action_, &QComboBox::currentIndexChanged, this, &WorktreeComparisonDialog::saveOptions);
    connect(note_, &QLineEdit::textChanged, this, &WorktreeComparisonDialog::saveOptions);
    connect(snippets_, &QCheckBox::toggled, this, &WorktreeComparisonDialog::saveOptions);
    connect(files_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (column == 1 || column == 2) {
            if (item->checkState(1) == Qt::Checked || item->checkState(2) == Qt::Checked) {
                marked_.insert(item);
            } else {
                marked_.remove(item);
            }
            integrate_->setEnabled(!marked_.isEmpty());
            return;
        }
        if (!item->data(0, kSegment).isValid()) {
            return;
        }
        selected_.removeOne(item);
        if (item->checkState(0) == Qt::Checked) {
            selected_.append(item);
        }
        review_->setEnabled(!selected_.isEmpty() || !interfaceDraft_.issues.isEmpty());
    });
}

void WorktreeComparisonDialog::markSources(QTreeWidgetItem* item, const WorktreePair& pair, const OverlapSegment* part) {
    if (comparison_.incomplete || second_->count() < 2) {
        return;
    }
    if (pair.left && (!part || part->left.text != part->base.text)) {
        item->setCheckState(1, Qt::Unchecked);
    }
    if (pair.right && (!part || part->right.text != part->base.text)) {
        item->setCheckState(2, Qt::Unchecked);
    }
}

namespace {

class InterfaceReview final : public QDialog {
public:
    InterfaceReview(QWidget* parent, WorktreeComparison pair, const QList<GitWorktree>& trees, QString checkpoints,
                    bool coordinate)
        : QDialog(parent), pair_(std::move(pair)), checkpoints_(std::move(checkpoints)) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(tr("Check Interfaces…"));
        resize(scaled(kWidth), scaled(kHeight));
        auto* layout = new QVBoxLayout(this);
        auto* scope = new QLabel(tr("Select changed Python files. Only direct imports and module functions are checked. "
                                    "No finding proves compatibility."), this);
        scope->setWordWrap(true);
        layout->addWidget(scope);
        auto* controls = new QHBoxLayout;
        destination_->setObjectName("interfaceDestination");
        destination_->addItem(tr("No destination"));
        for (const auto& tree : trees) {
            if (!tree.missing && !tree.bare && tree.path != pair_.left.source.path && tree.path != pair_.right.source.path) {
                destination_->addItem(choiceLabel(tree), tree.path);
            }
        }
        destination_->setMinimumContentsLength(10);
        destination_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        direction_->addItems({tr("Both directions"), QStringLiteral("A → B"), QStringLiteral("B → A")});
        all_->setChecked(true);
        controls->addWidget(all_);
        controls->addWidget(destination_, 1);
        controls->addWidget(direction_);
        controls->addWidget(run_);
        layout->addLayout(controls);
        setupPanes(layout);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        add_ = buttons->addButton(tr("Use Selected Calls"), QDialogButtonBox::ActionRole);
        add_->setObjectName("addInterfaceIssues");
        add_->setVisible(coordinate && !pair_.incomplete);
        add_->setEnabled(false);
        layout->addWidget(buttons);
        connect(add_, &QPushButton::clicked, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(all_, &QCheckBox::toggled, this, [this](bool checked) {
            clearResults();
            const QSignalBlocker blocker(files_);
            for (int i = 0; i < files_->count(); ++i) {
                files_->item(i)->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
            }
        });
        connect(files_, &QListWidget::itemChanged, this, &InterfaceReview::clearResults);
        connect(direction_, &QComboBox::currentIndexChanged, this, &InterfaceReview::populate);
        connect(destination_, &QComboBox::currentIndexChanged, this, &InterfaceReview::clearResults);
        run_->setObjectName("runInterfaces");
        connect(run_, &QPushButton::clicked, this, &InterfaceReview::analyze);
    }

    ~InterfaceReview() override {
        if (cancelled_) {
            cancelled_->store(true);
        }
    }

    Coordination draft() const {
        Coordination draft;
        draft.destination = result_.destination;
        for (int i = 0; i < rows_->topLevelItemCount(); ++i) {
            const auto* row = rows_->topLevelItem(i);
            if (row->checkState(0) != Qt::Checked) {
                continue;
            }
            const auto& call = result_.calls.at(row->data(0, Qt::UserRole).toLongLong());
            const auto& issue = call.issue;
            const auto& change = result_.changes.at(call.change);
            const auto origin = !change.current.count ? tr("Ancestor") : issue.definitionRight ? tr("B") : tr("A");
            const auto other = issue.definitionRight ? tr("A") : tr("B");
            QStringList lines{issue.name, origin + u' ' + at(issue.definitionPath, issue.definitionLine),
                              other + u' ' + at(issue.callPath, issue.callLine), issue.reason};
            if (result_.destination) {
                lines << tr("Destination") + u' ' + (call.integratedLine ? at(issue.callPath, call.integratedLine) : QString())
                         + u' ' + call.integratedReason;
            }
            draft.items.append(textFromOthers(lines.join(u'\n')));
            draft.issues.append(issue);
        }
        return draft;
    }

private:
    static QString at(const QString& path, int line) {
        return path + u':' + QString::number(line);
    }

    void setupPanes(QVBoxLayout* layout) {
        auto* split = new QSplitter(Qt::Vertical, this);
        auto* top = new QSplitter(split);
        top->addWidget(files_);
        for (qsizetype i = 0; i < pair_.rows.size(); ++i) {
            const auto& row = pair_.rows.at(i);
            for (const bool right : {false, true}) {
                const auto& file = right ? row.right : row.left;
                if (file && (file->path.endsWith(".py") || file->oldPath.endsWith(".py"))) {
                    auto* item = new QListWidgetItem((right ? tr("B") : tr("A")) + u' ' + file->path, files_);
                    item->setCheckState(Qt::Checked);
                    selections_.append(IntegrationSelection{i, right, {}});
                }
            }
        }
        top->addWidget(rows_);
        rows_->setObjectName("interfaceResults");
        rows_->setHeaderLabels({tr("Direction"), tr("Function or call"), tr("Result")});
        rows_->setRootIsDecorated(false);
        rows_->header()->setSectionResizeMode(QHeaderView::Interactive);
        rows_->setColumnWidth(1, scaled(240));
        top->setStretchFactor(1, 1);
        auto* panes = new QSplitter(split);
        for (auto* pane : {before_, after_, target_}) {
            panes->addWidget(pane);
            pane->setReadOnly(true);
            pane->setLineWrapMode(QPlainTextEdit::NoWrap);
        }
        target_->setObjectName("interfaceTarget");
        target_->hide();
        layout->addWidget(split, 1);
        connect(rows_, &QTreeWidget::currentItemChanged, this, &InterfaceReview::preview);
        connect(rows_, &QTreeWidget::itemChanged, this, [this] {
            bool checked = false;
            for (int i = 0; i < rows_->topLevelItemCount(); ++i) {
                checked |= rows_->topLevelItem(i)->checkState(0) == Qt::Checked;
            }
            add_->setEnabled(checked);
        });
    }

    void clearResults() {
        rows_->clear();
        result_ = {};
        add_->setEnabled(false);
        preview(nullptr);
    }

    void analyze() {
        if (cancelled_) {
            cancelled_->store(true);
            reset();
            return;
        }
        clearResults();
        QList<IntegrationSelection> selected;
        for (int i = 0; i < files_->count(); ++i) {
            if (files_->item(i)->checkState() == Qt::Checked) {
                selected.append(selections_.at(i));
            }
        }
        files_->setEnabled(false);
        all_->setEnabled(false);
        destination_->setEnabled(false);
        direction_->setEnabled(false);
        run_->setText(tr("Cancel Analysis"));
        cancelled_ = std::make_shared<std::atomic_bool>(false);
        auto* watcher = new QFutureWatcher<PythonInterfaces>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token = cancelled_] {
            watcher->deleteLater();
            if (cancelled_ != token || token->load()) {
                return;
            }
            reset();
            result_ = watcher->result();
            populate();
        });
        watcher->setFuture(QtConcurrent::run(comparisonPool(), &inspectPythonInterfaces, pair_, selected,
                                             destination_->currentData().toString(), checkpoints_, cancelled_));
    }

    void reset() {
        cancelled_.reset();
        files_->setEnabled(true);
        all_->setEnabled(true);
        destination_->setEnabled(true);
        direction_->setEnabled(true);
        run_->setText(tr("Analyze"));
    }

    void populate() {
        rows_->clear();
        add_->setEnabled(false);
        const auto show = [this](bool right) {
            return direction_->currentIndex() == 0 || direction_->currentIndex() == (right ? 2 : 1);
        };
        const QSignalBlocker blocker(rows_);
        for (qsizetype i = 0; i < result_.changes.size(); ++i) {
            const auto& change = result_.changes.at(i);
            if (show(change.right)) {
                auto* row = new QTreeWidgetItem(rows_, {change.right ? tr("B") : tr("A"), change.name, change.summary});
                row->setData(0, Qt::UserRole, -i - 1);
            }
        }
        for (qsizetype i = 0; i < result_.calls.size(); ++i) {
            const auto& call = result_.calls.at(i);
            const auto& issue = call.issue;
            if (show(issue.definitionRight)) {
                auto* row = new QTreeWidgetItem(rows_, {issue.definitionRight ? QStringLiteral("B → A") : QStringLiteral("A → B"),
                                                         at(issue.callPath, issue.callLine), issue.reason});
                row->setData(0, Qt::UserRole, i);
                if (!add_->isHidden()) {
                    row->setCheckState(0, Qt::Unchecked);
                }
            }
        }
        for (const auto& reason : result_.skipped) {
            new QTreeWidgetItem(rows_, {tr("Review"), {}, reason});
        }
        if (!rows_->topLevelItemCount()) {
            new QTreeWidgetItem(rows_, {tr("Review"), {}, tr("No matching changes in selection")});
        }
        auto* first = rows_->topLevelItem(0);
        rows_->setCurrentItem(first);
        preview(first);
    }

    void preview(QTreeWidgetItem* item) {
        before_->clear();
        after_->clear();
        target_->hide();
        target_->clear();
        if (!item || !item->data(0, Qt::UserRole).isValid()) {
            before_->setPlainText(item ? item->text(2) : QString());
            return;
        }
        const auto index = item->data(0, Qt::UserRole).toLongLong();
        const auto* call = index < 0 ? nullptr : &result_.calls.at(index);
        const auto& change = result_.changes.at(call ? call->change : -index - 1);
        const auto definition = [&](const QString& label, const OverlapRange& range) {
            return range.count ? label + u' ' + at(change.path, range.start + 1) + u'\n' + range.text : QString();
        };
        const auto current = definition(change.right ? tr("B") : tr("A"), change.current);
        const auto ancestor = definition(tr("Ancestor"), change.ancestor);
        if (!call) {
            before_->setPlainText(ancestor);
            after_->setPlainText(current + u'\n' + change.parameters.join(u'\n'));
            return;
        }
        before_->setPlainText(change.name + u'\n' + (current.isEmpty() ? ancestor : current));
        after_->setPlainText(at(call->issue.callPath, call->issue.callLine) + u'\n' + call->importText + u'\n'
                             + call->expression + u'\n' + call->issue.reason);
        if (result_.destination) {
            target_->setPlainText(tr("Destination") + u'\n' + call->integratedExpression + u'\n' + call->integratedReason);
            target_->show();
        }
    }

    WorktreeComparison pair_;
    QString checkpoints_;
    QList<IntegrationSelection> selections_;
    PythonInterfaces result_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    QListWidget* files_ = new QListWidget(this);
    QCheckBox* all_ = new QCheckBox(tr("Select all"), this);
    QComboBox* destination_ = new QComboBox(this);
    QComboBox* direction_ = new QComboBox(this);
    QTreeWidget* rows_ = new QTreeWidget(this);
    QPlainTextEdit* before_ = new QPlainTextEdit(this);
    QPlainTextEdit* after_ = new QPlainTextEdit(this);
    QPlainTextEdit* target_ = new QPlainTextEdit(this);
    QPushButton* run_ = new QPushButton(tr("Analyze"), this);
    QPushButton* add_ = nullptr;
};

}  // namespace

void WorktreeComparisonDialog::inspectInterfaces() {
    auto* review = new InterfaceReview(this, comparison_, trees_, checkpoints_, !review_->isHidden());
    connect(review, &QDialog::accepted, this, [this, review] {
        interfaceDraft_ = review->draft();
        review_->setEnabled(!interfaceDraft_.issues.isEmpty() || !selected_.isEmpty());
        review_->setFocus();
    });
    review->open();
}

void WorktreeComparisonDialog::inspectIntegration() {
    QList<IntegrationSelection> selected;
    for (QTreeWidgetItemIterator it(files_); *it; ++it) {
        auto* item = *it;
        if (!marked_.contains(item)) {
            continue;
        }
        const bool part = item->data(0, kSegment).isValid();
        const auto row = (part ? item->parent() : item)->data(0, Qt::UserRole).toLongLong();
        for (int side : {1, 2}) {
            if (item->checkState(side) == Qt::Checked) {
                selected.append(IntegrationSelection{row, side == 2, part ? std::optional(segment(item)) : std::nullopt});
            }
        }
    }
    auto* dialog = new WorktreeIntegrationDialog(this, comparison_, std::move(selected), trees_, checkpoints_, project_, publish_, draft_);
    dialog->show();
}

void WorktreeComparisonDialog::cancelAnalysis() {
    if (analysisToken_) {
        analysisToken_->store(true);
        analysisToken_.reset();
    }
    analyze_->setText(tr("Analyze Overlaps"));
}

void WorktreeComparisonDialog::analyze() {
    if (analysisToken_) {
        cancelAnalysis();
        return;
    }
    analysisToken_ = std::make_shared<std::atomic_bool>(false);
    analyze_->setText(tr("Cancel Analysis"));
    auto* watcher = new QFutureWatcher<QList<OverlapAnalysis>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token = analysisToken_] {
        watcher->deleteLater();
        if (token != analysisToken_ || token->load()) {
            return;
        }
        cancelAnalysis();
        analyze_->setEnabled(false);
        analysis_ = watcher->result();
        populateSegments();
    });
    watcher->setFuture(QtConcurrent::run(comparisonPool(), &analyzeOverlaps, comparison_, analysisToken_, second_->count() > 1));
}

void WorktreeComparisonDialog::populateSegments() {
    const QSignalBlocker block(files_);
    int unknown = 0;
    for (int i = 0; i < files_->topLevelItemCount(); ++i) {
        auto* group = files_->topLevelItem(i);
        for (int j = 0; j < group->childCount(); ++j) {
            auto* file = group->child(j);
            const auto index = file->data(0, Qt::UserRole).toLongLong();
            const auto& analysis = analysis_.at(index);
            unknown += !analysis.reason.isEmpty();
            int count = 0;
            for (qsizetype k = 0; k < analysis.segments.size(); ++k) {
                const auto& part = analysis.segments.at(k);
                auto* item = new QTreeWidgetItem(file, {tr("Ancestor %1").arg(location(part.base)), location(part.left),
                                                        location(part.right), segmentLabel(part)});
                item->setData(0, kSegment, k);
                const auto& pair = comparison_.rows.at(index);
                markSources(item, pair, &part);
                if (!review_->isHidden() && !comparison_.incomplete && pair.left && pair.right) {
                    item->setCheckState(0, Qt::Unchecked);
                }
                if (part.kind == Result::Overlap) {
                    overlaps_.append(item);
                    ++count;
                }
            }
            const auto label = fileLabel(comparison_.rows.at(index), analysis, count);
            file->setText(3, label);
            file->setToolTip(3, Qt::convertFromPlainText(label));
            file->setExpanded(count > 0);
        }
    }
    counts_->setText(tr("Overlaps: %1 · Unknown: %2 · Separate edits may still conflict.").arg(overlaps_.size()).arg(unknown));
    only_->setEnabled(true);
    previous_->setEnabled(!overlaps_.isEmpty());
    next_->setEnabled(!overlaps_.isEmpty());
}

const OverlapSegment& WorktreeComparisonDialog::segment(QTreeWidgetItem* item) const {
    return analysis_.at(item->parent()->data(0, Qt::UserRole).toLongLong()).segments.at(item->data(0, kSegment).toLongLong());
}

void WorktreeComparisonDialog::filter() {
    const bool only = only_->isChecked();
    for (int i = 0; i < files_->topLevelItemCount(); ++i) {
        auto* group = files_->topLevelItem(i);
        for (int j = 0; j < group->childCount(); ++j) {
            auto* file = group->child(j);
            bool visible = !only || !analysis_.at(file->data(0, Qt::UserRole).toLongLong()).reason.isEmpty();
            for (int k = 0; k < file->childCount(); ++k) {
                auto* item = file->child(k);
                item->setHidden(only && segment(item).kind != Result::Overlap);
                visible |= !item->isHidden();
            }
            file->setHidden(!visible);
        }
    }
    if (only) {
        files_->setCurrentItem(nullptr);
        navigate(1);
    }
}

void WorktreeComparisonDialog::navigate(int direction) {
    if (overlaps_.isEmpty()) {
        return;
    }
    auto index = overlaps_.indexOf(files_->currentItem());
    if (index < 0) {
        index = direction > 0 ? -1 : 0;
    }
    auto* item = overlaps_.at((index + direction + overlaps_.size()) % overlaps_.size());
    item->parent()->parent()->setExpanded(true);
    item->parent()->setExpanded(true);
    files_->setCurrentItem(item);
    files_->scrollToItem(item);
}

void WorktreeComparisonDialog::showSegment(QTreeWidgetItem* item) {
    message_->hide();
    const auto& part = segment(item);
    const bool coordinate = item->data(0, Qt::CheckStateRole).isValid();
    action_->setEnabled(coordinate);
    snippets_->setEnabled(coordinate);
    note_->setEnabled(coordinate);
    left_->setPlainText(numbered(tr("A"), part.left));
    ancestor_->setPlainText(numbered(tr("Ancestor"), part.base));
    right_->setPlainText(numbered(tr("B"), part.right));
    const QSignalBlocker action(action_), note(note_), snippets(snippets_);
    action_->setCurrentIndex(item->data(0, kAction).toInt());
    note_->setText(item->data(0, kNote).toString());
    snippets_->setChecked(item->data(0, kSnippet).toBool());
    detail_->show();
}

void WorktreeComparisonDialog::saveOptions() {
    auto* item = files_->currentItem();
    if (item && item->data(0, kSegment).isValid()) {
        const QSignalBlocker block(files_);
        item->setData(0, kAction, action_->currentIndex());
        item->setData(0, kNote, note_->text());
        item->setData(0, kSnippet, snippets_->isChecked());
    }
}

QString WorktreeComparisonDialog::instructions(QTreeWidgetItem* item) const {
    const auto& pair = comparison_.rows.at(item->parent()->data(0, Qt::UserRole).toLongLong());
    const auto& part = segment(item);
    const bool snippets = item->data(0, kSnippet).toBool();
    const auto source = [snippets](const QString& label, const QString& path, const OverlapRange& range) {
        QString text = label + QStringLiteral(" · ") + textFromOthers(path).simplified() + QStringLiteral(" · ") + location(range);
        if (snippets && range.count) {
            text += u'\n' + tr("Source excerpt:") + u'\n' + textFromOthers(range.text);
        }
        return text;
    };
    QStringList lines{source(tr("Ancestor"), pair.left->oldPath, part.base),
                      source(tr("A: %1").arg(nameOf(comparison_.left.source)), pair.left->path, part.left),
                      source(tr("B: %1").arg(nameOf(comparison_.right.source)), pair.right->path, part.right),
                      action_->itemText(item->data(0, kAction).toInt())};
    const auto note = item->data(0, kNote).toString().trimmed();
    if (!note.isEmpty()) {
        lines.append(note);
    }
    return lines.join(u'\n');
}

Coordination WorktreeComparisonDialog::coordination() const {
    const auto& left = comparison_.left;
    const auto& right = comparison_.right;
    Coordination result{left.source.path, right.source.path, comparison_.base, left.tree, right.tree, {}, left.source, right.source, {}};
    result.issues = interfaceDraft_.issues;
    result.destination = interfaceDraft_.destination;
    result.items = interfaceDraft_.items;
    for (auto* item : selected_) {
        result.pairs.append(comparison_.rows.at(item->parent()->data(0, Qt::UserRole).toLongLong()));
        result.items.append(instructions(item));
    }
    return result;
}

}  // namespace je
