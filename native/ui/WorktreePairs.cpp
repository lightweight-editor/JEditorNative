#include "ui/WorktreePairs.h"

#include "core/LspTypes.h"
#include "core/WorkerPools.h"
#include "ui/CodeEditor.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTextCursor>
#include <QTextDocument>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kWidth = 1050;
constexpr int kHeight = 620;
constexpr int kShort = 8;

QThreadPool* pairPool() {
    static auto* pool = createWorkerPool(2);
    return pool;
}

QString label(const GitWorktree& tree) {
    return tree.branch.isEmpty() ? tree.head.left(kShort) : tree.branch;
}

QString choice(const GitWorktree& tree) {
    return label(tree) + QStringLiteral(" · ") + QDir::toNativeSeparators(tree.path);
}

}  // namespace

WorktreePairs::WorktreePairs(QWidget* parent, QList<GitWorktree> trees, QString checkpoints, OpenPair openPair)
    : QDialog(parent), trees_(std::move(trees)), checkpoints_(std::move(checkpoints)), grid_(new QTableWidget(this)),
      tree_(new QComboBox(this)), path_(new QLineEdit(this)), status_(new QLabel(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Worktree Pairs"));
    resize(scaled(kWidth), scaled(kHeight));
    path_->setObjectName("pairPath");
    path_->setPlaceholderText(tr("Filter by paths changed on both sides"));
    tree_->setObjectName("refreshTree");
    auto* reload = new QPushButton(tr("Refresh Tree"), this);
    auto* top = new QHBoxLayout;
    top->addWidget(path_, 1);
    top->addWidget(tree_, 1);
    top->addWidget(reload);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    cancel_ = buttons->addButton(tr("Cancel Queue"), QDialogButtonBox::ActionRole);
    retry_ = buttons->addButton(tr("Retry Pair"), QDialogButtonBox::ActionRole);
    open_ = buttons->addButton(tr("Open Pair…"), QDialogButtonBox::ActionRole);
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(grid_, 1);
    layout->addWidget(status_);
    layout->addWidget(buttons);
    populate();
    connect(path_, &QLineEdit::textChanged, this, &WorktreePairs::filter);
    connect(grid_, &QTableWidget::currentCellChanged, this, &WorktreePairs::updateButtons);
    connect(grid_, &QTableWidget::cellActivated, open_, &QPushButton::click);
    connect(reload, &QPushButton::clicked, this, [this] { refresh(tree_->currentIndex()); });
    connect(retry_, &QPushButton::clicked, this, [this] { start(selected()); });
    connect(cancel_, &QPushButton::clicked, this, &WorktreePairs::cancel);
    connect(open_, &QPushButton::clicked, this, [this, openPair] { openPair(this, cells_.at(selected()).result); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    refresh(-1);
}

void WorktreePairs::done(int result) {
    if (IntegrationDraftDialog::closeUnder(this)) {
        QDialog::done(result);
    }
}

WorktreePairs::~WorktreePairs() {
    for (const auto& cell : std::as_const(cells_)) {
        if (cell.token) {
            cell.token->store(true);
        }
    }
}

void WorktreePairs::populate() {
    const int count = static_cast<int>(trees_.size());
    grid_->setObjectName("worktreePairs");
    grid_->setRowCount(count);
    grid_->setColumnCount(count);
    grid_->setSelectionMode(QAbstractItemView::SingleSelection);
    grid_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    grid_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    grid_->verticalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    grid_->horizontalHeader()->setMinimumSectionSize(scaled(140));
    grid_->verticalHeader()->setMinimumSectionSize(grid_->fontMetrics().height() * 4);
    grid_->verticalHeader()->setMaximumWidth(scaled(160));
    for (int i = 0; i < count; ++i) {
        const auto& tree = trees_.at(i);
        tree_->addItem(choice(tree), tree.path);
        auto* header = new QTableWidgetItem(label(tree));
        header->setToolTip(Qt::convertFromPlainText(tree.path));
        grid_->setHorizontalHeaderItem(i, header);
        grid_->setVerticalHeaderItem(i, header->clone());
        for (int j = 0; j < count; ++j) {
            auto* item = new QTableWidgetItem;
            grid_->setItem(i, j, item);
            if (j <= i) {
                item->setFlags(Qt::NoItemFlags);
                item->setBackground(palette().alternateBase());
                continue;
            }
            item->setData(Qt::UserRole, cells_.size());
            item->setTextAlignment(Qt::AlignCenter);
            cells_.append(Cell{item, {}, {}, {}});
        }
    }
    grid_->setCurrentCell(0, 1);
}

void WorktreePairs::refresh(int tree) {
    for (qsizetype i = 0; i < cells_.size(); ++i) {
        const auto* item = cells_.at(i).item;
        if (tree < 0 || item->row() == tree || item->column() == tree) {
            start(i);
        }
    }
}

void WorktreePairs::start(qsizetype index) {
    auto& cell = cells_[index];
    if (cell.token) {
        cell.token->store(true);
    }
    cell.token = std::make_shared<std::atomic_bool>(false);
    cell.result = {};
    cell.summary = {};
    cell.item->setText(tr("Comparing worktrees…"));
    cell.item->setToolTip({});
    filter();
    using Summary = std::pair<WorktreeComparison, PairSummary>;
    auto* watcher = new QFutureWatcher<Summary>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, index, token = cell.token] {
        watcher->deleteLater();
        auto& ready = cells_[index];
        if (token != ready.token || token->load()) {
            return;
        }
        ready.token.reset();
        const auto result = watcher->result();
        ready.result = result.first;
        ready.summary = result.second;
        const auto& summary = ready.summary;
        if (!ready.result.error.isEmpty()) {
            ready.item->setText(tr("Unknown · Retry"));
            ready.item->setToolTip(Qt::convertFromPlainText(ready.result.error));
        } else {
            ready.item->setText(tr("Both %1 · Same %2\nUnknown %3\nNot analyzed")
                                    .arg(summary.both).arg(summary.same)
                                    .arg(ready.result.incomplete ? tr("Incomplete") : QString::number(summary.unknown)));
            ready.item->setToolTip(Qt::convertFromPlainText(ready.result.base + u'\n' + summary.paths.mid(0, 20).join(u'\n')));
        }
        filter();
    });
    const auto& left = trees_.at(cell.item->row());
    const auto& right = trees_.at(cell.item->column());
    watcher->setFuture(QtConcurrent::run(pairPool(), [a = left.path, b = right.path, folder = checkpoints_, token = cell.token] {
        const auto result = compareWorktrees(a, b, folder, token);
        return Summary{result, summarizePair(result)};
    }));
}

void WorktreePairs::cancel() {
    for (auto& cell : cells_) {
        if (cell.token) {
            cell.token->store(true);
            cell.token.reset();
            cell.item->setText(tr("Cancelled"));
        }
    }
    filter();
}

void WorktreePairs::filter() {
    const auto path = QDir::fromNativeSeparators(path_->text());
    for (const auto& cell : std::as_const(cells_)) {
        const bool show = path.isEmpty() || !cell.result.captured.isValid() || cell.result.incomplete
            || std::any_of(cell.summary.paths.begin(), cell.summary.paths.end(), [&path](const QString& name) {
                   return name.contains(path, Qt::CaseInsensitive);
               });
        cell.item->setFlags(show ? Qt::ItemIsEnabled | Qt::ItemIsSelectable : Qt::NoItemFlags);
    }
    updateButtons();
}

qsizetype WorktreePairs::selected() const {
    auto* item = grid_->currentItem();
    return item && (item->flags() & Qt::ItemIsEnabled) ? item->data(Qt::UserRole).toLongLong() : -1;
}

void WorktreePairs::updateButtons() {
    const auto index = selected();
    const auto* cell = index < 0 ? nullptr : &cells_.at(index);
    const auto waiting = std::count_if(cells_.cbegin(), cells_.cend(), [](const Cell& item) { return bool(item.token); });
    cancel_->setEnabled(waiting > 0);
    retry_->setEnabled(cell && !cell->token);
    open_->setEnabled(cell && cell->result.captured.isValid());
    QString text = tr("%1 pairs · %2 pending · Open any pair to check interfaces, even with no shared edits. Unsaved edits excluded.")
                       .arg(cells_.size()).arg(waiting);
    if (cell && !cell->result.error.isEmpty()) {
        text += u'\n' + cell->result.error;
    } else if (cell && cell->result.captured.isValid()) {
        text += u'\n' + tr("%1 and %2 · Common ancestor %3 · %4")
                            .arg(label(cell->result.left.source), label(cell->result.right.source), cell->result.base.left(kShort),
                                 cell->result.captured.toString(Qt::ISODate));
    }
    status_->setText(text);
}


namespace {

QString resultLabel(IntegrationStatus status) {
    switch (status) {
    case IntegrationStatus::Same: return WorktreeIntegrationDialog::tr("Same content and mode");
    case IntegrationStatus::Missing: return WorktreeIntegrationDialog::tr("Missing");
    case IntegrationStatus::Different: return WorktreeIntegrationDialog::tr("Different");
    case IntegrationStatus::Unknown: return WorktreeIntegrationDialog::tr("Unknown");
    }
    return {};
}

QString previewText(const WorktreeVersion& version, const TreeChange& file) {
    const auto content = worktreeContent(version, file);
    using Kind = WorktreeContent::Kind;
    QString text = label(version.source) + QStringLiteral(" · ") + file.path + u' ' + QString::fromLatin1(file.newMode) + u'\n';
    switch (content.kind) {
    case Kind::Text: return text + content.text;
    case Kind::Empty: return text + WorktreeIntegrationDialog::tr("Empty file");
    case Kind::Deleted: return text + WorktreeIntegrationDialog::tr("Missing");
    case Kind::Binary: return text + WorktreeIntegrationDialog::tr("Binary file") + u' ' + QString::fromLatin1(file.newBlob);
    case Kind::Link: return text + WorktreeIntegrationDialog::tr("Symbolic link");
    case Kind::Submodule: return text + WorktreeIntegrationDialog::tr("Submodule");
    case Kind::TooLarge: return text + WorktreeIntegrationDialog::tr("Too large to preview");
    case Kind::Unavailable: return text + WorktreeIntegrationDialog::tr("Snapshot unavailable. Refresh to try again.");
    }
    return {};
}

}  // namespace

WorktreeIntegrationDialog::WorktreeIntegrationDialog(QWidget* parent, const WorktreeComparison& comparison, QList<IntegrationSelection> selected,
                                                     const QList<GitWorktree>& trees, const QString& checkpoints, const QString& project, Publish publish,
                                                     const IntegrationDraftHooks& draft)
    : QDialog(parent), comparison_(comparison), selected_(std::move(selected)), checkpoints_(checkpoints), project_(project),
      draft_(draft), destination_(new QComboBox(this)), status_(new QLabel(this)), files_(new QTreeWidget(this)), decision_(new QComboBox(this)),
      reason_(new QLineEdit(this)), refresh_(new QPushButton(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Check Integration"));
    resize(scaled(kWidth), scaled(kHeight));
    destination_->setObjectName("integrationDestination");
    for (const auto& tree : trees) {
        if (tree.path != comparison.left.source.path && tree.path != comparison.right.source.path && !tree.bare && !tree.missing) {
            destination_->addItem(choice(tree), tree.path);
        }
    }
    destination_->setPlaceholderText(tr("Choose the integration worktree…"));
    destination_->setCurrentIndex(destination_->count() == 1 ? 0 : -1);
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    auto* layout = new QVBoxLayout(this);
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Destination"), this));
    top->addWidget(destination_, 1);
    top->addWidget(refresh_);
    layout->addLayout(top);
    layout->addWidget(status_);
    layOutReview(layout);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    adopt_ = buttons->addButton(tr("Preview in Editor…"), QDialogButtonBox::ActionRole);
    adopt_->setObjectName("previewAdoption");
    adopt_->setVisible(bool(draft_.editor));
    connect(adopt_, &QPushButton::clicked, this, &WorktreeIntegrationDialog::openDraft);
    publish_ = buttons->addButton(tr("Use in Acceptance"), QDialogButtonBox::ActionRole);
    publish_->setVisible(bool(publish));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(publish_, &QPushButton::clicked, this, [this, publish] {
        if (previewDraft_ || refreshRequired_ || hasUnsavedDraft()) {
            updateButton();
            return;
        }
        const auto report = check_.report;
        accept();
        publish(report);
    });
    connect(destination_, &QComboBox::currentIndexChanged, this, &WorktreeIntegrationDialog::refresh);
    connect(refresh_, &QPushButton::clicked, this, [this] {
        if (token_) {
            stop();
            status_->setText(tr("Cancelled"));
        } else {
            refresh();
        }
    });
    refresh();
}

void WorktreeIntegrationDialog::layOutReview(QVBoxLayout* layout) {
    files_->setObjectName("integrationItems");
    files_->setHeaderLabels({tr("Source"), tr("File"), tr("Result"), tr("Decision"), tr("Reason")});
    files_->header()->setSectionResizeMode(QHeaderView::Stretch);
    files_->setRootIsDecorated(false);
    files_->setUniformRowHeights(true);
    auto* split = new QSplitter(Qt::Vertical, this);
    split->addWidget(files_);
    auto* row = new QSplitter(split);
    for (auto& pane : panes_) {
        pane = new QPlainTextEdit(row);
        pane->setReadOnly(true);
        pane->setLineWrapMode(QPlainTextEdit::NoWrap);
    }
    split->addWidget(row);
    layout->addWidget(split, 1);
    decision_->setObjectName("integrationDecision");
    decision_->addItems({tr("Pending"), tr("Equivalent"), tr("Needs changes"), tr("Do not adopt yet")});
    reason_->setObjectName("integrationReason");
    reason_->setPlaceholderText(tr("Explain the decision before using it in acceptance"));
    auto* controls = new QHBoxLayout;
    controls->addWidget(decision_);
    controls->addWidget(reason_, 1);
    layout->addLayout(controls);
    connect(files_, &QTreeWidget::currentItemChanged, this, &WorktreeIntegrationDialog::preview);
    connect(decision_, &QComboBox::currentIndexChanged, this, &WorktreeIntegrationDialog::edit);
    connect(reason_, &QLineEdit::textChanged, this, &WorktreeIntegrationDialog::edit);
}

WorktreeIntegrationDialog::~WorktreeIntegrationDialog() {
    if (token_) {
        token_->store(true);
    }
    if (previewToken_) {
        previewToken_->store(true);
    }
}

void WorktreeIntegrationDialog::stop() {
    if (token_) {
        token_->store(true);
        token_.reset();
    }
    if (previewToken_) {
        previewToken_->store(true);
        previewToken_.reset();
    }
    refresh_->setText(tr("Refresh"));
    refresh_->setEnabled(destination_->currentIndex() >= 0);
}

void WorktreeIntegrationDialog::refresh() {
    stop();
    files_->clear();
    preview();
    adopt_->setEnabled(false);
    publish_->setEnabled(false);
    if (destination_->currentIndex() < 0) {
        status_->setText(tr("Choose the integration worktree…"));
        return;
    }
    status_->setText(tr("Comparing worktrees…"));
    refresh_->setText(tr("Cancel"));
    token_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<IntegrationCheck>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token = token_, unsaved = hasUnsavedDraft()] {
        watcher->deleteLater();
        if (token != token_ || token->load()) {
            return;
        }
        stop();
        const auto result = watcher->result();
        if (!result.error.isEmpty()) {
            status_->setText(result.error);
            return;
        }
        check_ = result;
        refreshRequired_ = unsaved || hasUnsavedDraft();
        fill();
    });
    watcher->setFuture(QtConcurrent::run(pairPool(), &checkIntegration, comparison_, selected_, destination_->currentData().toString(),
                                         checkpoints_, check_.report, token_));
}

void WorktreeIntegrationDialog::fill() {
    const auto& report = check_.report;
    int changed = 0;
    for (qsizetype i = 0; i < report.items.size(); ++i) {
        const auto& item = report.items.at(i);
        const auto& selection = selected_.at(i);
        QString file = item.path;
        if (selection.segment) {
            const auto& range = selection.right ? selection.segment->right : selection.segment->left;
            file += range.count ? tr(" · Lines %1–%2").arg(range.start + 1).arg(range.start + range.count)
                                : tr(" · After line %1").arg(range.start);
        }
        QString result = resultLabel(item.status);
        if (item.changed) {
            result += tr(" · Changed");
            ++changed;
        }
        const auto& source = report.roots.at(selection.right ? 1 : 0);
        auto* row = new QTreeWidgetItem(files_, {label(source), file, result, decision_->itemText(static_cast<int>(item.decision)), item.reason});
        row->setToolTip(0, Qt::convertFromPlainText(source.path));
        row->setToolTip(1, Qt::convertFromPlainText(file));
        row->setToolTip(2, Qt::convertFromPlainText(result));
    }
    QString text = tr("Destination %1 · %2 changed · Unsaved edits excluded. Refresh the pair if a source changed.")
                       .arg(report.tree.left(kShort)).arg(changed);
    if (pathKey(project_) != pathKey(report.destination)) {
        text += u'\n' + tr("Open this comparison in the destination window to use it in acceptance.");
    } else if (refreshRequired_) {
        text += u'\n' + tr("Save in the editor and refresh before using this report in acceptance.");
    }
    status_->setText(text);
    files_->setCurrentItem(files_->topLevelItem(0));
    updateButton();
}

qsizetype WorktreeIntegrationDialog::current() const {
    return files_->indexOfTopLevelItem(files_->currentItem());
}

void WorktreeIntegrationDialog::preview() {
    if (previewToken_) {
        previewToken_->store(true);
    }
    const auto index = current();
    const QSignalBlocker decision(decision_), reason(reason_);
    decision_->setEnabled(index >= 0);
    reason_->setEnabled(index >= 0);
    for (auto* pane : panes_) {
        pane->clear();
    }
    if (index < 0) {
        reason_->clear();
        decision_->setCurrentIndex(0);
        return;
    }
    const auto& item = check_.report.items.at(index);
    reason_->setText(item.reason);
    decision_->setCurrentIndex(static_cast<int>(item.decision));
    previewToken_ = std::make_shared<std::atomic_bool>(false);
    using Texts = std::array<QString, 3>;
    auto* watcher = new QFutureWatcher<Texts>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, index, token = previewToken_] {
        watcher->deleteLater();
        if (token->load()) {
            return;
        }
        const auto texts = watcher->result();
        const auto& selection = selected_.at(index);
        for (size_t i = 0; i < panes_.size(); ++i) {
            auto* pane = panes_.at(i);
            pane->setPlainText(texts.at(i));
            if (selection.segment) {
                const auto& target = check_.report.items.at(index);
                const auto& range = i == 1 ? selection.segment->right : selection.segment->left;
                const int start = i == 2 ? target.targetStart : range.start;
                const int count = i == 2 ? target.targetCount : range.count;
                if (start < 0) {
                    continue;
                }
                auto cursor = pane->textCursor();
                cursor.movePosition(QTextCursor::NextBlock, QTextCursor::MoveAnchor, start + 1);
                if (count) {
                    cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, count);
                }
                pane->setTextCursor(cursor);
                pane->centerCursor();
            }
        }
    });
    watcher->setFuture(QtConcurrent::run(pairPool(), [versions = check_.versions, files = check_.files.at(index), token = previewToken_]() mutable {
        Texts texts;
        for (size_t i = 0; i < texts.size() && !token->load(); ++i) {
            versions.at(i).store.git.cancelled = token;
            texts.at(i) = previewText(versions.at(i), files.at(i));
        }
        return texts;
    }));
}

void WorktreeIntegrationDialog::edit() {
    const auto index = current();
    if (index < 0) {
        return;
    }
    auto& item = check_.report.items[index];
    item.decision = static_cast<IntegrationDecision>(decision_->currentIndex());
    item.reason = reason_->text();
    auto* row = files_->currentItem();
    row->setText(3, decision_->currentText());
    row->setText(4, item.reason);
    row->setToolTip(4, Qt::convertFromPlainText(item.reason));
    updateButton();
}

void WorktreeIntegrationDialog::updateButton() {
    const auto& report = check_.report;
    const bool explained = std::all_of(report.items.begin(), report.items.end(), [](const IntegrationItem& item) {
        return item.decision == IntegrationDecision::Pending || !item.reason.trimmed().isEmpty();
    });
    const bool here = !report.items.isEmpty() && pathKey(project_) == pathKey(report.destination);
    publish_->setEnabled(here && explained && !refreshRequired_ && !previewDraft_ && !hasUnsavedDraft());
    QList<ChangeRef> refs;
    for (int i = 0; i < report.items.size() && i < selected_.size(); ++i) {
        const auto& item = report.items.at(i);
        if (selected_.at(i).segment && item.status != IntegrationStatus::Same) {
            refs.append(changeRef(report, item));
        }
    }
    const bool activeProject = !draft_.project || pathKey(draft_.project()) == pathKey(report.destination);
    adopt_->setEnabled(here && activeProject && bool(draft_.editor) && validAdoptionSelection(refs) && !previewDraft_);
    adopt_->setToolTip(refs.isEmpty() ? tr("Analyze overlaps and select a missing segment in the comparison.")
                                      : tr("Review up to 20 files and 100 changes in the destination window."));
}

bool WorktreeIntegrationDialog::hasUnsavedDraft() const {
    for (const auto& path : adopted_) {
        auto* editor = draft_.editor(project_, path, IntegrationDraftHooks::Access::Find);
        if (editor && (editor->isSaving() || editor->document()->isModified())) {
            return true;
        }
    }
    return false;
}

void WorktreeIntegrationDialog::openDraft() {
    if (previewDraft_ || !adopt_->isEnabled()) {
        return;
    }
    previewDraft_ = new IntegrationDraftDialog(this, comparison_, check_, selected_, checkpoints_, draft_, static_cast<int>(current()));
    destination_->setEnabled(false);
    refresh_->setEnabled(false);
    updateButton();
    connect(previewDraft_, &IntegrationDraftDialog::adopted, this, [this](const QString& path) {
        if (!adopted_.contains(path)) {
            adopted_.append(path);
        }
        refreshRequired_ = true;
        status_->setText(tr("Save in the editor and refresh before using this report in acceptance."));
    });
    connect(previewDraft_, &QDialog::finished, this, [this](int result) {
        previewDraft_.clear();
        destination_->setEnabled(true);
        refresh_->setEnabled(true);
        if (result == QDialog::Accepted) {
            refresh();
        } else {
            updateButton();
        }
    });
    previewDraft_->show();
}

void WorktreeIntegrationDialog::done(int result) {
    if (previewDraft_ && !previewDraft_->close()) {
        return;
    }
    stop();
    QDialog::done(result);
}

}  // namespace je
