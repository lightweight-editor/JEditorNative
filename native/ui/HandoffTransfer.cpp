#include "ui/HandoffTransfer.h"

#include "core/AgentHandoff.h"
#include "core/HandoffAnchors.h"
#include "core/ReviewComments.h"
#include "core/WorkerPools.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/HandoffReplies.h"
#include "ui/TestsPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTextBlock>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <utility>

namespace je {

namespace {

using Kind = PackageItem::Kind;
using DraftKind = HandoffItem::Kind;

QPushButton* action(QHBoxLayout* layout, const QString& text, const QString& name) {
    auto* button = new QPushButton(text);
    button->setAutoDefault(false);
    button->setObjectName(name);
    layout->addWidget(button);
    return button;
}

QLabel* label(QVBoxLayout* layout, const QString& text = {}) {
    auto* value = new QLabel(text);
    value->setWordWrap(true);
    value->setTextFormat(Qt::PlainText);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(value);
    return value;
}

QPlainTextEdit* previewPane(QVBoxLayout* layout, const QString& name) {
    auto* pane = new QPlainTextEdit;
    pane->setObjectName(name);
    pane->setReadOnly(true);
    layout->addWidget(pane, 1);
    return pane;
}

QString summary(const PackageItem& item) {
    switch (item.kind) {
    case Kind::Scope:
        return item.path;
    case Kind::Test:
        return item.node;
    case Kind::Comment:
        return QStringLiteral("%1:%2–%3").arg(item.path).arg(item.line).arg(item.line + item.lines - 1);
    case Kind::Criterion:
        return HandoffTransfer::tr("Criterion") + QStringLiteral(" · ") + item.text;
    }
    return {};
}

QString externalLabel(const ImportedItem& entry) {
    return HandoffTransfer::tr("External · %1/%2").arg(entry.packageId, entry.item.id);
}

QString newId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString editableLine(QString text) {
    return text.replace(QStringLiteral("\r\n"), QStringLiteral(" ")).replace(u'\r', u' ').replace(u'\n', u' ').replace(u'\t', u' ');
}

void warn(QWidget* parent, const QString& text) {
    QMessageBox box(QMessageBox::Warning, HandoffTransfer::tr("Handoff file"), text, QMessageBox::Ok, parent);
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

QThreadPool* filePool() {
    static auto* pool = createWorkerPool(1);
    return pool;
}

}  // namespace

void AgentHandoffDialog::openTransfer() {
    if (queue_->project() != project_ || project_.isEmpty() || !form_->isEnabled()) return;
    if (!transfer_) transfer_ = std::make_shared<HandoffTransfer>(this);
    transfer_->open();
}

HandoffTransfer::HandoffTransfer(AgentHandoffDialog* owner) : owner_(owner), window_(new QDialog(owner)) {
    window_->setObjectName(QStringLiteral("handoffTransfer"));
    window_->setWindowModality(Qt::WindowModal);
    window_->setWindowTitle(tr("Handoff file"));
    window_->resize(760, 620);
    auto* layout = new QVBoxLayout(window_);
    destination_ = label(layout);
    tabs_ = new QTabWidget;
    tabs_->setObjectName(QStringLiteral("handoffTransferTabs"));
    layout->addWidget(tabs_, 1);
    const auto tab = [this](const QString& title) {
        auto* page = new QWidget;
        tabs_->addTab(page, title);
        return new QVBoxLayout(page);
    };
    createImport(tab(tr("Open file")));
    createInbox(tab(tr("In this window")));
    createExport(tab(tr("Export copy")));
    replies_ = std::make_shared<HandoffReplies>(this, tab(tr("Check replies")));
    auto* bar = new QHBoxLayout;
    layout->addLayout(bar);
    bar->addStretch();
    auto* close = action(bar, tr("Close"), "packageClose");
    QObject::connect(close, &QPushButton::clicked, window_, &QDialog::reject);
    QObject::connect(window_, &QDialog::finished, owner_, [this] {
        ++generation_;
        incoming_ = {};
        package_ = {};
        bytes_.clear();
        input_->clear();
        output_->clear();
        outgoing_->clear();
        copy_->clear();
    });
}

bool HandoffTransfer::current() const {
    return window_->isVisible() && owner_->queue_->project() == owner_->project_;
}

void HandoffTransfer::open() {
    if (window_->isVisible()) {
        window_->raise();
        return;
    }
    ++generation_;
    tabs_->setEnabled(true);
    save_->setEnabled(false);
    count_->clear();
    destination_->setText(tr("Destination · %1\nBranch · %2 · %3")
                          .arg(QDir::toNativeSeparators(owner_->project_), owner_->branch(),
                               owner_->unsaved_ && owner_->unsaved_() ? tr("Unsaved changes") : tr("Saved files")));
    source_->clear();
    entries_->clear();
    include_->setEnabled(false);
    open_->setEnabled(true);
    refreshInbox();
    replies_->refresh();
    const auto* receipt = owner_->history_.current();
    tabs_->setTabEnabled(2, receipt != nullptr);
    tabs_->setCurrentIndex(receipt && owner_->isVisible() ? 2 : 0);
    window_->show();
    if (receipt) {
        const int number = receipt->number;
        owner_->comments_->whenLoaded(window_, [this, number, generation = generation_] {
            if (current() && generation == generation_) {
                if (const auto* selected = owner_->history_.find(number)) exportReceipt(*selected);
            }
        });
    }
}

void HandoffTransfer::createImport(QVBoxLayout* layout) {
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    open_ = action(row, tr("Open handoff file…"), "packageOpen");
    row->addStretch();
    source_ = label(layout);
    entries_ = new QListWidget;
    entries_->setObjectName("packageItems");
    layout->addWidget(entries_, 1);
    input_ = previewPane(layout, "packageInput");
    include_ = new QPushButton(tr("Keep checked items in this window"));
    include_->setAutoDefault(false);
    include_->setObjectName("packageKeep");
    layout->addWidget(include_);
    QObject::connect(open_, &QPushButton::clicked, window_, [this] {
        readFile(QFileDialog::getOpenFileName(window_, tr("Open handoff file…"), {}, "JSON (*.json)"));
    });
    QObject::connect(include_, &QPushButton::clicked, window_, [this] { includeChecked(); });
}

void HandoffTransfer::readFile(const QString& path) {
    if (path.isEmpty() || !current()) return;
    open_->setEnabled(false);
    include_->setEnabled(false);
    auto* watcher = new QFutureWatcher<PackageRead>(window_);
    QObject::connect(watcher, &QFutureWatcherBase::finished, window_, [this, watcher, generation = generation_] {
        watcher->deleteLater();
        if (!current() || generation != generation_) return;
        open_->setEnabled(true);
        include_->setEnabled(incoming_.package.has_value());
        auto read = watcher->result();
        if (!read.package) {
            warn(window_, read.error);
        } else if (inbox_.conflicts(*read.package) ||
                   (incoming_.package && read.package->id == incoming_.package->id && read.package != incoming_.package)) {
            warn(window_, tr("This list ID has different content. The previous selection is unchanged."));
        } else {
            showFile(std::move(read));
        }
    });
    watcher->setFuture(QtConcurrent::run(filePool(), &loadPackage, path, owner_->project_));
}

void HandoffTransfer::showFile(PackageRead read) {
    QSet<QString> checked;
    if (incoming_.package && incoming_.package == read.package) {
        for (int i = 0; i < entries_->count(); ++i) {
            const auto* entry = entries_->item(i);
            if ((entry->flags() & Qt::ItemIsEnabled) && entry->checkState() == Qt::Checked) {
                checked.insert(read.package->items.at(i).id);
            }
        }
    }
    incoming_ = std::move(read);
    const auto& package = *incoming_.package;
    source_->setText(tr("External list %1 · verify all claims locally").arg(package.id));
    entries_->clear();
    for (const auto& item : package.items) {
        const bool kept = inbox_.contains(package.id, item.id);
        QString state = tr("Check manually");
        if (kept) {
            state = tr("Already included");
        } else if (incoming_.missing.contains(item.id)) {
            state = tr("Source missing");
        } else if (item.kind == Kind::Test) {
            state = owner_->tests_->knowsExternalTest(item.node) ? tr("Local match") : tr("Source missing");
        } else if (item.kind == Kind::Scope) {
            state = tr("Local match");
        }
        auto* row = new QListWidgetItem(QStringLiteral("%1 · %2 · %3").arg(state, item.id, summary(item)), entries_);
        row->setCheckState(kept || checked.contains(item.id) ? Qt::Checked : Qt::Unchecked);
        if (kept) row->setFlags(row->flags() & ~Qt::ItemIsEnabled);
    }
    input_->setPlainText(QString::fromUtf8(encodePackage(package)));
    include_->setEnabled(true);
}

void HandoffTransfer::includeChecked() {
    if (!incoming_.package || !current()) return;
    QSet<QString> checked;
    for (int i = 0; i < entries_->count(); ++i) {
        if (entries_->item(i)->checkState() == Qt::Checked) checked.insert(incoming_.package->items.at(i).id);
    }
    if (checked.isEmpty()) return;
    if (!inbox_.include(*incoming_.package, checked)) {
        warn(window_, tr("Keep up to 100 items in this window."));
        return;
    }
    refreshInbox();
    showFile(incoming_);
    tabs_->setCurrentIndex(1);
}

void HandoffTransfer::createInbox(QVBoxLayout* layout) {
    label(layout, tr("Check items for the draft. Select a comment to place it or a test to compare it."));
    selected_ = new QListWidget;
    selected_->setObjectName("packageInbox");
    layout->addWidget(selected_, 1);
    details_ = previewPane(layout, "packageDetails");
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    locate_ = action(row, tr("Place comment…"), "packageLocate");
    review_ = action(row, tr("Compare test…"), "packageCompare");
    auto* remove = action(row, tr("Remove item"), "packageRemove");
    auto* draft = action(row, tr("Add checked to draft"), "packageDraft");
    auto* reply = action(row, tr("Reply…"), "packageReply");
    QObject::connect(reply, &QPushButton::clicked, window_, [this] {
        const int index = selected_->currentRow();
        if (index >= 0) replies_->compose(inbox_.items.at(index));
    });
    QObject::connect(selected_, &QListWidget::currentRowChanged, window_, [this](int i) { showItem(i); });
    QObject::connect(remove, &QPushButton::clicked, window_, [this] {
        const int index = selected_->currentRow();
        if (index < 0) return;
        inbox_.items.removeAt(index);
        delete selected_->takeItem(index);
        showItem(selected_->currentRow());
        if (incoming_.package) showFile(incoming_);
    });
    QObject::connect(locate_, &QPushButton::clicked, window_, [this] { locate(selected_->currentRow()); });
    QObject::connect(review_, &QPushButton::clicked, window_, [this] { reviewTest(selected_->currentRow()); });
    QObject::connect(draft, &QPushButton::clicked, window_, [this] { addDraft(); });
}

void HandoffTransfer::refreshInbox() {
    QSet<QString> checked;
    for (int i = 0; i < selected_->count(); ++i) {
        const auto* row = selected_->item(i);
        if (row->checkState() == Qt::Checked) checked.insert(row->data(Qt::UserRole).toString());
    }
    selected_->clear();
    for (const auto& entry : std::as_const(inbox_.items)) {
        const auto* comment = owner_->comments_->find(entry.localComment);
        QString place;
        if (entry.item.kind == Kind::Comment) {
            place = (comment && !comment->handled ? commentPlace(*comment) : tr("Unplaced")) + QStringLiteral(" · ");
        }
        auto* row = new QListWidgetItem(place + summary(entry.item) + QStringLiteral(" · ") + externalLabel(entry), selected_);
        const auto key = entry.packageId + u'/' + entry.item.id;
        row->setData(Qt::UserRole, key);
        row->setCheckState(checked.contains(key) ? Qt::Checked : Qt::Unchecked);
    }
    selected_->setCurrentRow(selected_->count() ? 0 : -1);
    showItem(selected_->currentRow());
}

void HandoffTransfer::showItem(int row) {
    const bool valid = row >= 0 && row < inbox_.items.size();
    const auto* entry = valid ? &inbox_.items.at(row) : nullptr;
    const auto* placed = entry ? owner_->comments_->find(entry->localComment) : nullptr;
    locate_->setEnabled(entry && entry->item.kind == Kind::Comment && (!placed || placed->handled));
    review_->setEnabled(entry && entry->item.kind == Kind::Test);
    details_->clear();
    if (!entry) return;
    HandoffPackage package{.id = entry->packageId, .version = 2, .items = {entry->item}};
    details_->setPlainText(externalLabel(*entry) + u'\n' + QString::fromUtf8(encodePackage(package)));
}

void HandoffTransfer::reviewTest(int row) {
    if (!current() || row < 0) return;
    const auto entry = inbox_.items.at(row);
    if (!owner_->tests_->reviewExternalTest(entry.item.node, externalLabel(entry), entry.item.observation)) {
        warn(window_, tr("Select a local pytest report with this exact node first."));
        return;
    }
    window_->accept();
    if (owner_->isVisible()) owner_->reject();
}

QString HandoffTransfer::addSelected(HandoffDraft& draft) const {
    QHash<QString, int> comments;
    QHash<QString, QString> tests;
    QList<ImportedItem> criteria;
    for (int i = 0; i < selected_->count(); ++i) {
        if (selected_->item(i)->checkState() != Qt::Checked) continue;
        const auto& entry = inbox_.items.at(i);
        const auto& item = entry.item;
        const auto key = entry.packageId + u'/' + item.id;
        if (item.kind == Kind::Comment) {
            const auto* comment = owner_->comments_->find(entry.localComment);
            if (!comment || comment->handled) return tr("Place the checked comments before adding them.");
            draft.addComment(*comment);
            comments.insert(key, comment->id);
        } else if (item.kind == Kind::Test) {
            const auto size = draft.items.size();
            if (!owner_->tests_->importTest(item.node, draft) || size == draft.items.size()) {
                return tr("Choose new tests from one matching local report.");
            }
            draft.items.last().external = true;
            tests.insert(key, draft.items.last().nodeId);
        } else if (item.kind == Kind::Scope) {
            const auto title = item.path.startsWith(u'!') ? tr("Do not modify") : tr("In scope");
            draft.items.append({DraftKind::Scope, title, item.path, 0, {}, true});
        } else {
            criteria.append(entry);
        }
    }
    for (const auto& entry : criteria) {
        const auto key = entry.packageId + u'/' + entry.item.link;
        if (!entry.item.link.isEmpty() && !comments.contains(key) && !tests.contains(key)) {
            return tr("Check the linked comment or test too.");
        }
        draft.items.append({DraftKind::Criterion, externalLabel(entry), entry.item.text, comments.value(key), tests.value(key), true});
    }
    return {};
}

void HandoffTransfer::addDraft() {
    if (!current()) return;
    if (owner_->activePart_ >= 0 || owner_->draft_.purpose != HandoffPurpose::Work) {
        warn(window_, tr("Return to a regular draft before adding external items."));
        return;
    }
    auto draft = owner_->draft_;
    const auto error = addSelected(draft);
    if (!error.isEmpty()) {
        warn(window_, error);
        return;
    }
    if (draft.items.size() == owner_->draft_.items.size() || !owner_->acceptAddition(draft.preview()) || !current()) return;
    owner_->draft_ = std::move(draft);
    window_->accept();
    owner_->edit();
}

void HandoffTransfer::createExport(QVBoxLayout* layout) {
    label(layout, tr("Review the complete JSON before saving. Free text may contain sensitive information."));
    outgoing_ = new QTreeWidget;
    outgoing_->setObjectName("packageExportItems");
    outgoing_->setHeaderLabels({tr("Include"), tr("Attach text"), tr("Item")});
    outgoing_->setRootIsDecorated(false);
    outgoing_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    outgoing_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    layout->addWidget(outgoing_, 1);
    copy_ = new QLineEdit;
    copy_->setObjectName("packageText");
    copy_->setPlaceholderText(tr("Edit this copy only"));
    copy_->setMaxLength(HandoffPackage::kMaxBytes);
    layout->addWidget(copy_);
    observations_ = new QCheckBox(tr("Version 2 · attach available observations for checked tests"));
    observations_->setObjectName("packageObservations");
    layout->addWidget(observations_);
    count_ = label(layout);
    output_ = previewPane(layout, "packageOutput");
    save_ = new QPushButton(tr("Save copy as…"));
    save_->setObjectName("packageSave");
    save_->setAutoDefault(false);
    save_->setEnabled(false);
    layout->addWidget(save_);
    QObject::connect(outgoing_, &QTreeWidget::currentItemChanged, window_, [this] { selectCopy(); });
    QObject::connect(outgoing_, &QTreeWidget::itemChanged, window_, [this] { preview(); });
    QObject::connect(observations_, &QCheckBox::toggled, window_, [this] { preview(); });
    QObject::connect(copy_, &QLineEdit::textEdited, window_, [this](const QString& text) {
        auto* row = outgoing_->currentItem();
        if (!row) return;
        auto& item = package_.items[outgoing_->indexOfTopLevelItem(row)];
        item.text = text;
        if (item.kind == Kind::Criterion) row->setText(2, summary(item));
        preview();
    });
    QObject::connect(save_, &QPushButton::clicked, window_, [this] { saveAs(); });
}

void HandoffTransfer::exportReceipt(const HandoffReceipt& receipt) {
    receipt_ = receipt.number;
    package_ = {.id = newId(), .previous = previous_.value(receipt_), .tree = receipt.point ? receipt.point->tree : QString()};
    observations_->setChecked(false);
    const QSignalBlocker blocked(outgoing_);
    outgoing_->clear();
    QHash<int, QString> comments;
    QHash<QString, QString> tests;
    const auto add = [this](PackageItem item, bool missing = false, bool unlinked = false) {
        item.id = QString::number(package_.items.size() + 1);
        auto* row = new QTreeWidgetItem(outgoing_);
        const bool criterion = item.kind == Kind::Criterion;
        row->setText(0, item.id);
        row->setText(2, summary(item));
        row->setCheckState(0, Qt::Unchecked);
        if (item.kind == Kind::Comment) {
            row->setCheckState(1, Qt::Unchecked);
        } else {
            row->setText(1, criterion ? tr("Free text") : tr("Location only"));
        }
        if (missing) {
            row->setText(1, tr("Source missing"));
            row->setDisabled(true);
        } else if (unlinked) {
            row->setText(1, tr("Free text") + QStringLiteral(" · ") + tr("Source missing"));
        }
        package_.items.append(item);
        return item.id;
    };
    for (const auto& scope : receipt.scope) add({.kind = Kind::Scope, .path = scope});
    for (int id : receipt.activeComments()) {
        const auto* comment = owner_->comments_->find(id);
        if (!comment) {
            add({.kind = Kind::Comment, .path = QStringLiteral("#%1").arg(id)}, true);
        } else if (!comment->handled) {
            comments[id] = add({.kind = Kind::Comment, .path = comment->path, .line = comment->line, .lines = comment->lines,
                                .deleted = comment->deletedLine, .tree = comment->tree, .text = editableLine(comment->text)});
        }
    }
    const auto nodes = owner_->tests_->handoffTargets(receipt_);
    if (receipt.needsTests() && nodes.isEmpty()) add({.kind = Kind::Test, .node = tr("Source missing")}, true);
    for (const auto& node : nodes) {
        const auto path = owner_->tests_->projectNode(receipt_, node);
        const auto id = add({.kind = Kind::Test, .node = path, .observation = owner_->tests_->handoffObservation(receipt_, node)},
                            path.isEmpty());
        if (!path.isEmpty()) tests.insert(node, id);
    }
    for (int index = 0; index < receipt.criteria.size(); ++index) {
        if (!receipt.activeCriterion(index)) continue;
        const auto& criterion = receipt.criteria.at(index);
        const auto link = criterion.commentId ? comments.value(criterion.commentId) : tests.value(criterion.nodeId);
        const bool unlinked = link.isEmpty() && (criterion.commentId || !criterion.nodeId.isEmpty());
        add({.kind = Kind::Criterion, .text = editableLine(criterion.text), .link = link}, false, unlinked);
    }
    outgoing_->setCurrentItem(outgoing_->topLevelItem(0));
    selectCopy();
    preview();
}

void HandoffTransfer::selectCopy() {
    const auto index = outgoing_->indexOfTopLevelItem(outgoing_->currentItem());
    const auto* item = index < 0 || index >= package_.items.size() ? nullptr : &package_.items.at(index);
    copy_->setEnabled(item && (item->kind == Kind::Comment || item->kind == Kind::Criterion));
    copy_->setText(item ? item->text : QString());
}

void HandoffTransfer::preview() {
    HandoffPackage copy = package_;
    copy.items.clear();
    copy.version = observations_->isChecked() ? 2 : 1;
    QSet<QString> selected;
    for (int i = 0; i < outgoing_->topLevelItemCount(); ++i) {
        auto* row = outgoing_->topLevelItem(i);
        if (row->isDisabled() || row->checkState(0) != Qt::Checked) continue;
        auto item = package_.items.at(i);
        if (item.kind == Kind::Comment && row->checkState(1) != Qt::Checked) item.text.clear();
        selected.insert(item.id);
        copy.items.append(item);
    }
    for (auto& item : copy.items) {
        if (!selected.contains(item.link)) item.link.clear();
    }
    bytes_ = encodePackage(copy);
    const auto error = copy.items.isEmpty() ? tr("Check items to export.") : decodePackage(bytes_).error;
    save_->setEnabled(error.isEmpty());
    const auto info = copy.tree.isEmpty() ? tr("No checkpoint for this handoff") : QString();
    count_->setText(tr("Handoff #%1 · %2 items · %3 bytes").arg(receipt_).arg(copy.items.size()).arg(bytes_.size())
                    + u' ' + info + u' ' + error);
    output_->setPlainText(bytes_.size() <= HandoffPackage::kMaxBytes ? QString::fromUtf8(bytes_) : error);
}

void HandoffTransfer::saveAs() {
    if (!current() || bytes_.isEmpty()) return;
    const auto path = QFileDialog::getSaveFileName(window_, tr("Save copy as…"), package_.id + ".json", "JSON (*.json)");
    if (path.isEmpty() || !current()) return;
    const auto id = package_.id;
    const auto read = decodePackage(bytes_);
    if (!read.package) return;
    const auto digest = fingerprint(*read.package);
    tabs_->setEnabled(false);
    auto* watcher = new QFutureWatcher<QString>(window_);
    QObject::connect(watcher, &QFutureWatcherBase::finished, window_, [this, watcher, id, digest, number = receipt_, generation = generation_] {
        watcher->deleteLater();
        if (watcher->result().isEmpty()) {
            previous_[number] = id;
            exporters_[digest] = number;
        }
        if (!current() || generation != generation_) return;
        tabs_->setEnabled(true);
        if (!watcher->result().isEmpty()) {
            warn(window_, watcher->result());
            return;
        }
        package_.previous = id;
        package_.id = newId();
        preview();
        count_->setText(tr("Saved %1. The next copy will have a new ID.").arg(id) + u'\n' + count_->text());
    });
    watcher->setFuture(QtConcurrent::run(filePool(), &savePackage, path, bytes_));
}

namespace {

class AnchorPicker final : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(HandoffTransfer)
public:
    AnchorPicker(QWidget* parent, CheckpointQueue* queue, ImportedItem entry, std::function<void(ReviewComment)> confirmed,
                 bool jump = false)
        : QDialog(parent), queue_(queue), entry_(std::move(entry)), confirmed_(std::move(confirmed)) {
        setObjectName("packageAnchor");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(tr("Place comment…"));
        resize(720, 560);
        auto* layout = new QVBoxLayout(this);
        label(layout, externalLabel(entry_) + QStringLiteral(" · ") + summary(entry_.item) + u'\n' + entry_.item.tree);
        auto* paths = new QHBoxLayout;
        layout->addLayout(paths);
        auto* source = action(paths, tr("Choose source worktree…"), "packageSource");
        auto* local = action(paths, tr("Choose local file…"), "packageLocal");
        status_ = label(layout);
        places_ = new QComboBox;
        places_->setObjectName("packageCandidates");
        places_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        layout->addWidget(places_);
        text_ = previewPane(layout, "packageContext");
        text_->setLineWrapMode(QPlainTextEdit::NoWrap);
        range_ = label(layout);
        comment_ = new QLineEdit(entry_.item.text);
        comment_->setObjectName("packageComment");
        comment_->setPlaceholderText(tr("Enter a comment for this range"));
        layout->addWidget(comment_);
        auto* buttons = new QHBoxLayout;
        layout->addLayout(buttons);
        confirm_ = action(buttons, tr("Create local comment"), "packageConfirm");
        if (jump) {
            comment_->hide();
            comment_->setText(tr("Open location"));
            confirm_->setText(tr("Open location"));
        }
        auto* cancel = action(buttons, tr("Cancel"), "packageCancel");
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(source, &QPushButton::clicked, this, [this] {
            const auto root = QFileDialog::getExistingDirectory(this, tr("Choose source worktree…"), queue_->project());
            if (!root.isEmpty()) search(root, {});
        });
        connect(local, &QPushButton::clicked, this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("Choose local file…"), queue_->project());
            if (!path.isEmpty()) search({}, QDir(queue_->project()).relativeFilePath(path));
        });
        connect(places_, &QComboBox::currentIndexChanged, this, [this] { choose(); });
        connect(text_, &QPlainTextEdit::selectionChanged, this, [this] { updateRange(); });
        connect(comment_, &QLineEdit::textChanged, this, [this] { updateRange(); });
        connect(confirm_, &QPushButton::clicked, this, [this] { confirm(); });
        connect(this, &QDialog::finished, this, [this] { cancelled_->store(true); });
        search({}, {});
    }

    ~AnchorPicker() override { cancelled_->store(true); }

private:
    void search(const QString& source, const QString& path) {
        cancelled_->store(true);
        cancelled_ = std::make_shared<std::atomic_bool>(false);
        const auto token = cancelled_;
        status_->setText(tr("Reading saved files…"));
        confirm_->setEnabled(false);
        places_->clear();
        text_->clear();
        auto found = std::make_shared<AnchorSearch>();
        queue_->run(this, [found, item = entry_.item, source, path, token](CheckpointStore store, const QString&) {
            if (token->load()) return;
            store.git.cancelled = token;
            *found = searchAnchors(item, store, source, path);
        }, [this, found, token, source] {
            if (token->load()) return;
            result_ = std::move(*found);
            QStringList status;
            if (!source.isEmpty()) {
                status << source << (result_.matchedSource ? tr("Source version matched") : tr("Source unavailable or changed"));
            }
            if (result_.truncated) status << tr("Partial search. Choose a local file to inspect it.");
            status << (result_.candidates.isEmpty() ? tr("Select lines in a saved local file.") : tr("Choose a match and check the selected lines."));
            if (result_.files.isEmpty()) status << tr("No local context. Choose a saved UTF-8 file up to 512 KiB.");
            status_->setText(status.join(u'\n'));
            const QSignalBlocker blocker(places_);
            for (const auto& match : std::as_const(result_.candidates)) {
                places_->addItem(QStringLiteral("%1:%2–%3").arg(match.path).arg(match.line).arg(match.line + match.lines - 1), match.path);
            }
            for (auto it = result_.files.cbegin(); it != result_.files.cend(); ++it) {
                if (places_->findData(it.key()) < 0) places_->addItem(it.key(), it.key());
            }
            places_->setCurrentIndex(places_->count() == 1 ? 0 : -1);
            places_->setPlaceholderText(tr("Choose a local range"));
            choose();
        });
    }

    void choose() {
        const auto index = places_->currentIndex();
        const auto path = places_->currentData().toString();
        text_->setPlainText(result_.files.value(path));
        if (index >= 0 && index < result_.candidates.size()) {
            const auto& match = result_.candidates.at(index);
            QTextCursor selection(text_->document()->findBlockByNumber(match.line - 1));
            selection.setPosition(text_->document()->findBlockByNumber(match.line + match.lines - 2).position(), QTextCursor::KeepAnchor);
            selection.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            text_->setTextCursor(selection);
        } else if (path == entry_.item.path) {
            const auto block = text_->document()->findBlockByNumber(entry_.item.line - 1);
            if (block.isValid()) text_->setTextCursor(QTextCursor(block));
        }
        text_->centerCursor();
        updateRange();
    }

    AnchorCandidate selection() const {
        const auto cursor = text_->textCursor();
        if (!cursor.hasSelection() || places_->currentIndex() < 0) return {};
        const int first = text_->document()->findBlock(cursor.selectionStart()).blockNumber();
        const int last = text_->document()->findBlock(cursor.selectionEnd() - 1).blockNumber();
        return {places_->currentData().toString(), first + 1, last - first + 1};
    }

    void updateRange() {
        const auto selected = selection();
        range_->setText(selected.path.isEmpty() ? tr("Unplaced") :
                        QStringLiteral("%1:%2–%3").arg(selected.path).arg(selected.line).arg(selected.line + selected.lines - 1));
        confirm_->setEnabled(!selected.path.isEmpty() && !comment_->text().trimmed().isEmpty());
    }

    void confirm() {
        const auto target = selection();
        if (target.path.isEmpty() || comment_->text().trimmed().isEmpty()) return;
        ReviewComment comment;
        comment.path = target.path;
        comment.line = target.line;
        comment.lines = target.lines;
        comment.tree = result_.tree;
        comment.code = result_.files.value(target.path).split(u'\n').mid(target.line - 1, target.lines).join(u'\n');
        comment.source = QStringLiteral("handoff:%1/%2").arg(entry_.packageId, entry_.item.id);
        comment.text = externalLabel(entry_) + u'\n' + comment_->text().trimmed();
        comment.written = QDateTime::currentDateTimeUtc();
        setEnabled(false);
        auto current = std::make_shared<bool>(false);
        queue_->run(this, [current, tree = comment.tree](const CheckpointStore& store, const QString&) {
            QString error;
            bool incomplete = false;
            *current = store.isValid() && snapshotTree(store, &error, &incomplete) == tree && !incomplete && error.isEmpty();
        }, [this, current, comment] {
            if (cancelled_->load()) return;
            setEnabled(true);
            if (!*current) {
                warn(this, tr("Saved files changed. Select the range again."));
                search({}, comment.path);
                return;
            }
            confirmed_(comment);
            accept();
        });
    }

    CheckpointQueue* queue_;
    ImportedItem entry_;
    std::function<void(ReviewComment)> confirmed_;
    std::shared_ptr<std::atomic_bool> cancelled_ = std::make_shared<std::atomic_bool>(false);
    AnchorSearch result_;
    QLabel* status_;
    QComboBox* places_;
    QPlainTextEdit* text_;
    QLabel* range_;
    QLineEdit* comment_;
    QPushButton* confirm_;
};

}  // namespace

bool HandoffTransfer::canClose() {
    return replies_->canClose();
}

void HandoffTransfer::jump(const ImportedItem& entry) {
    auto* picker = new AnchorPicker(window_, owner_->queue_, entry, [this, generation = generation_](const ReviewComment& comment) {
        if (!current() || generation != generation_) return;
        window_->accept();
        if (owner_->isVisible()) owner_->reject();
        emit owner_->locationRequested(QDir(owner_->project_).filePath(comment.path), comment.line);
    }, true);
    picker->open();
}

void HandoffTransfer::locate(int row) {
    if (!current() || row < 0) return;
    const auto entry = inbox_.items.at(row);
    locate_->setEnabled(false);
    owner_->comments_->whenLoaded(window_, [this, row, entry, generation = generation_] {
        if (!current() || generation != generation_ || row >= inbox_.items.size()) return;
        showItem(selected_->currentRow());
        const auto& selected = inbox_.items.at(row);
        if (selected.packageId != entry.packageId || selected.item.id != entry.item.id) return;
        const auto save = [this, row, entry, generation](const ReviewComment& comment) {
            if (!current() || generation != generation_ || row >= inbox_.items.size()) return;
            auto& local = inbox_.items[row];
            if (local.packageId != entry.packageId || local.item.id != entry.item.id) return;
            const int id = owner_->comments_->add(comment);
            if (!id) return;
            local.localComment = id;
            refreshInbox();
            selected_->setCurrentRow(row);
            selected_->item(row)->setCheckState(Qt::Checked);
        };
        auto* dialog = new AnchorPicker(window_, owner_->queue_, entry, save);
        dialog->open();
    });
}

}  // namespace je
