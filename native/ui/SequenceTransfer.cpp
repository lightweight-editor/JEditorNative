#include "ui/SequenceTransfer.h"

#include "ui/CaseSequenceDialog.h"
#include "ui/ElidingLabel.h"
#include "ui/TestsPanel.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTextDocument>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

namespace je {
namespace {

constexpr int kWidth = 820;
constexpr int kHeight = 720;
constexpr int kDescription = 100;
const auto filter = QStringLiteral("JSON (*.json)");

QComboBox* choice(QBoxLayout* layout, const QString& id) {
    auto* combo = new QComboBox;
    combo->setObjectName(id);
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    layout->addWidget(combo);
    return combo;
}

QTreeWidget* table(QBoxLayout* layout, const QString& id, const QStringList& headers) {
    auto* rows = new QTreeWidget;
    rows->setObjectName(id);
    rows->setUniformRowHeights(true);
    rows->setRootIsDecorated(false);
    rows->setHeaderLabels(headers);
    rows->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    rows->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    layout->addWidget(rows, 1);
    return rows;
}

QStringList droppedFiles(const QDropEvent* event) {
    if (!(event->possibleActions() & Qt::CopyAction)) return {};
    const auto urls = event->mimeData()->urls();
    if (urls.size() > SequenceFiles::kMaxFiles) return {};
    QStringList paths;
    for (const auto& url : urls) {
        if (!url.isLocalFile() || !url.host().isEmpty() || url.hasQuery() || url.hasFragment()) return {};
        const auto path = url.toLocalFile();
        if (path.startsWith("//") || !path.endsWith(".json", Qt::CaseInsensitive)) return {};
        paths.append(path);
    }
    return paths;
}

QString reportTitle(const SequenceSample& report) {
    return QStringLiteral("#%1 · %2 · %3").arg(report.trial.session).arg(report.title, report.directory);
}

template<typename Task, typename Done>
void exchangeFile(QObject* context, Task task, Done done) {
    using Result = decltype(task());
    auto* watcher = new QFutureWatcher<Result>(context);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, done] {
        watcher->deleteLater();
        done(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(std::move(task)));
}

}  // namespace

SequenceTransfer::SequenceTransfer(QWidget* parent, SequenceRuns* runs, int session)
    : QDialog(parent), runs_(runs), writing_(session != 0), project_(runs->project()) {
    setObjectName("sequenceTransfer");
    connect(this, &QDialog::rejected, [flag = cancelled_] { flag->store(true); });
    connect(this, &QObject::destroyed, [flag = cancelled_] { flag->store(true); });
    setWindowTitle(writing_ ? tr("Export sequence…") : tr("Open sequence…"));
    resize(scaled(kWidth), scaled(kHeight));
    auto* layout = new QVBoxLayout(this);
    addFiles(layout);
    if (writing_) addExport(layout, session);
    else addImport(layout);
    addPreview(layout);
    status_ = new QLabel;
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    confirm_ = buttons->addButton(writing_ ? tr("Save as new file…") : tr("Prepare trial"), QDialogButtonBox::ActionRole);
    confirm_->setObjectName("sequenceConfirm");
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(confirm_, &QPushButton::clicked, this, [this] { writing_ ? save() : prepare(); });
    connect(runs_, &SequenceRuns::changed, this, [this] { writing_ ? showPackage() : showSteps(); });
    connect(runs_, &SequenceRuns::projectReset, this, &QDialog::reject);
    if (writing_) updateNodes();
    else warn(tr("Choose or drop a sequence, optionally with its original handoff."));
}

void SequenceTransfer::addFiles(QVBoxLayout* layout) {
    auto* bar = new QHBoxLayout;
    layout->addLayout(bar);
    if (!writing_) {
        open_ = new QPushButton(tr("Open sequence with optional handoff…"));
        open_->setObjectName("sequenceOpenFiles");
        open_->setToolTip(tr("Choose or drop a sequence, optionally with its original handoff."));
        bar->addWidget(open_);
        connect(open_, &QPushButton::clicked, this, [this] {
            openFiles(QFileDialog::getOpenFileNames(this, open_->text(), {}, filter));
        });
    }
    choose_ = new QPushButton(tr("Open original handoff…"));
    bar->addWidget(choose_);
    connect(choose_, &QPushButton::clicked, this, [this] {
        openHandoff(QFileDialog::getOpenFileName(this, choose_->text(), {}, filter));
    });
    select_ = choice(layout, "sequenceChoice");
    summary_ = new ElidingLabel;
    summary_->setObjectName("sequenceSummary");
    summary_->setTextFormat(Qt::PlainText);
    layout->addWidget(summary_);
}

void SequenceTransfer::addPreview(QVBoxLayout* layout) {
    preview_ = new QPlainTextEdit;
    preview_->setObjectName("sequenceJson");
    preview_->setReadOnly(true);
    preview_->setAcceptDrops(false);
    if (writing_) {
        layout->addWidget(preview_, 1);
        return;
    }
    setAcceptDrops(true);
    previews_ = new QTabWidget;
    previews_->setObjectName("sequencePreviews");
    task_ = new QPlainTextEdit;
    task_->setObjectName("sequenceTask");
    task_->setReadOnly(true);
    task_->setAcceptDrops(false);
    previews_->addTab(task_, tr("Task and scope"));
    previews_->addTab(preview_, tr("Sequence JSON"));
    previews_->setTabEnabled(previews_->indexOf(task_), false);
    layout->addWidget(previews_, 1);
}

void SequenceTransfer::warn(const QString& text) {
    status_->setText(text);
    confirm_->setEnabled(text.isEmpty() && !busy_);
}

void SequenceTransfer::setBusy(bool busy) {
    busy_ = busy;
    if (open_) open_->setEnabled(!busy);
    choose_->setEnabled(!busy);
    select_->setEnabled(!busy);
    rows_->setEnabled(!busy);
    if (report_) report_->setEnabled(!busy);
    if (ordersView_) ordersView_->setEnabled(!busy);
    if (replacement_) replacement_->setEnabled(!busy);
    if (busy) warn(tr("Working…"));
}

void SequenceTransfer::require(const HandoffPackage& source, const QString& criterion) {
    required_ = reference(source);
    criterion_ = criterion;
    setSource(source);
}

void SequenceTransfer::openHandoff(const QString& path) {
    if (busy_ || path.isEmpty()) return;
    if (project_.isEmpty()) return warn(tr("Select a local run"));
    setBusy(true);
    exchangeFile(this, [path, root = project_] { return loadPackage(path, root); }, [this, path](const PackageRead& result) {
        setBusy(false);
        if (!result.package) return warn(originalError_ = result.error);
        const auto& source = *result.package;
        if (!required_.id.isEmpty() && required_ != reference(source))
            return warn(originalError_ = tr("Open the original handoff · %1").arg(required_.id));
        if (!writing_ && !package_.id.isEmpty()) {
            const auto reason = sequenceMismatch(source, package_);
            if (!reason.isEmpty()) return warn(originalError_ = reason);
        }
        sourcePath_ = path;
        originalError_.clear();
        setSource(source);
    });
}

void SequenceTransfer::setSource(const HandoffPackage& source) {
    handoff_ = source;
    if (!writing_) {
        showTask();
        return showSteps();
    }
    const QSignalBlocker block(select_);
    select_->clear();
    package_.source = reference(source);
    for (const auto& item : source.items) {
        if (item.kind != PackageItem::Criterion) continue;
        select_->addItem(item.id + QStringLiteral(" · ") + item.text.left(kDescription), item.id);
        select_->setItemData(select_->count() - 1, Qt::convertFromPlainText(item.text), Qt::ToolTipRole);
    }
    showPackage();
}

void SequenceTransfer::dragEnterEvent(QDragEnterEvent* event) {
    if (writing_ || busy_ || droppedFiles(event).isEmpty()) return event->ignore();
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void SequenceTransfer::dropEvent(QDropEvent* event) {
    const auto files = droppedFiles(event);
    if (writing_ || busy_ || files.isEmpty()) return event->ignore();
    event->setDropAction(Qt::CopyAction);
    event->accept();
    openFiles(files);
}

QString SequenceTransfer::checkFiles(const SequenceFiles& files) const {
    if (!files.package) return files.error;
    const auto& package = *files.package;
    if (package.id == package_.id && reference(package) != reference(package_))
        return tr("Source changed · %1").arg(package.id);
    if (!required_.id.isEmpty()) {
        if (package.source != required_) return tr("Open the original handoff · %1").arg(required_.id);
        if (package.criterion != criterion_) return tr("Missing acceptance criterion · %1").arg(criterion_);
    }
    if (handoff_) {
        if (!files.handoff) return sequenceMismatch(*handoff_, package);
        if (handoff_->id == files.handoff->id && reference(*handoff_) != package.source)
            return tr("Source changed · %1").arg(handoff_->id);
    }
    return {};
}

void SequenceTransfer::openFiles(const QStringList& paths) {
    if (writing_ || busy_ || paths.isEmpty() || cancelled_->load()) return;
    setBusy(true);
    exchangeFile(this, [paths, project = project_] { return loadSequenceFiles(paths, project); }, [this](const SequenceFiles& files) {
        if (cancelled_->load()) return;
        setBusy(false);
        const auto error = checkFiles(files);
        if (!error.isEmpty()) {
            attachmentError_ = package_.id.isEmpty() ? error : tr("Showing the previous selection. %1").arg(error);
            return warn(attachmentError_);
        }
        // 通過整組檢查才換掉畫面上的任務和順序，保留舊配對時禁止試跑。
        // Replace the task and orders together. A failed selection keeps the old preview with trials disabled.
        if (files.handoff) {
            handoff_ = files.handoff;
            sourcePath_ = files.sourcePath;
            originalError_.clear();
        }
        attachmentPath_ = files.attachmentPath;
        attachmentError_.clear();
        setPackage(*files.package, files.bytes);
    });
}

void SequenceTransfer::save() {
    showPackage();
    if (!confirm_->isEnabled()) return;
    const auto path = QFileDialog::getSaveFileName(this, windowTitle(), package_.id + ".json", filter,
                                                    nullptr, QFileDialog::DontConfirmOverwrite);
    if (!path.isEmpty()) saveAttachment(path);
}

void SequenceTransfer::saveAttachment(const QString& path) {
    if (busy_ || !writing_ || path.isEmpty()) return;
    showPackage();
    if (!confirm_->isEnabled()) return;
    setBusy(true);
    exchangeFile(this, [path, bytes = bytes_, original = sourcePath_, root = project_, source = package_.source, flag = cancelled_] {
        const auto actual = loadPackage(original, root);
        if (!actual.package || reference(*actual.package) != source) return tr("Source changed · %1").arg(source.id);
        return savePendingCopy(path, bytes, *flag);
    }, [this](const QString& error) {
        setBusy(false);
        if (error.isEmpty()) accept();
        else {
            showPackage();
            status_->setText(error);
        }
    });
}

void SequenceTransfer::addExport(QVBoxLayout* layout, int session) {
    package_.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    ordersView_ = table(layout, "sequenceOrders", {tr("Run"), tr("Target"), tr("Result")});
    for (const auto& sample : runs_->history()) {
        const auto& trial = sample.trial;
        const auto label = trial.plan.nodes.value(trial.plan.target);
        auto* row = new QTreeWidgetItem(ordersView_, {QString::number(trial.session), label, trialStatusText(trial.status())});
        row->setCheckState(0, trial.session == session ? Qt::Checked : Qt::Unchecked);
        row->setData(0, Qt::UserRole, trial.session);
    }
    auto* note = new QLabel(tr("Select up to three orders. Check only the names you want to disclose. Parameters may contain private data."));
    note->setWordWrap(true);
    layout->addWidget(note);
    rows_ = table(layout, "sequenceDisclose", {tr("Alias"), tr("Node ID")});
    connect(ordersView_, &QTreeWidget::itemChanged, this, &SequenceTransfer::updateNodes);
    connect(rows_, &QTreeWidget::itemChanged, this, &SequenceTransfer::showPackage);
    connect(select_, &QComboBox::currentIndexChanged, this, &SequenceTransfer::showPackage);
}

void SequenceTransfer::updateNodes() {
    const QSignalBlocker block(rows_);
    rows_->clear();
    orders_.clear();
    QStringList names;
    for (int i = 0; i < ordersView_->topLevelItemCount(); ++i) {
        const auto* row = ordersView_->topLevelItem(i);
        if (row->checkState(0) != Qt::Checked) continue;
        const auto sample = runs_->sample(row->data(0, Qt::UserRole).toInt());
        orders_.append(sample.projectOrder());
        names.append(orders_.last().nodes);
    }
    names.removeDuplicates();
    for (int i = 0; i < names.size(); ++i) {
        auto* row = new QTreeWidgetItem(rows_, {QStringLiteral("T%1").arg(i + 1), names.at(i)});
        row->setCheckState(0, Qt::Unchecked);
    }
    showPackage();
}

void SequenceTransfer::showPackage() {
    if (busy_) return;
    if (!originalError_.isEmpty()) return warn(originalError_);
    bytes_.clear();
    preview_->clear();
    summary_->clear();
    if (orders_.isEmpty() || orders_.size() > SequencePackage::kMaxOrders)
        return warn(tr("Select one to three trials."));
    int n = 0;
    for (int i = 0; i < ordersView_->topLevelItemCount(); ++i) {
        const auto* row = ordersView_->topLevelItem(i);
        if (row->checkState(0) != Qt::Checked) continue;
        const auto sample = runs_->sample(row->data(0, Qt::UserRole).toInt());
        if (!runs_->available(sample) || !orders_.at(n).valid() || !sample.projectOrder().sameRequest(orders_.at(n)))
            return warn(tr("Original test session closed or unavailable"));
        ++n;
    }
    if (!handoff_) return warn(tr("Open the original handoff to choose a criterion."));
    package_.criterion = select_->currentData().toString();
    if (package_.criterion.isEmpty()) return warn(tr("This handoff has no acceptance criteria."));
    QSet<QString> disclosed;
    for (int i = 0; i < rows_->topLevelItemCount(); ++i) {
        const auto* row = rows_->topLevelItem(i);
        if (row->checkState(0) == Qt::Checked) disclosed.insert(row->text(1));
    }
    package_.orders = maskSequences(orders_, disclosed);
    bytes_ = encodeSequence(package_);
    preview_->setPlainText(QString::fromUtf8(bytes_));
    summary_->setText(tr("%1 · %2 bytes").arg(package_.source.id).arg(bytes_.size()));
    warn(decodeSequence(bytes_).error);
}

void SequenceTransfer::addImport(QVBoxLayout* layout) {
    report_ = choice(layout, "sequenceReport");
    report_->addItem(tr("Select a local run"));
    reports_ = runs_->reports();
    for (const auto& sample : reports_) report_->addItem(reportTitle(sample));
    rows_ = table(layout, "sequenceMapping", {tr("Step"), tr("Requested"), tr("Local")});
    rows_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    replacement_ = choice(layout, "sequenceReplacement");
    connect(report_, &QComboBox::currentIndexChanged, this, &SequenceTransfer::showReport);
    connect(select_, &QComboBox::currentIndexChanged, this, &SequenceTransfer::showSteps);
    connect(rows_, &QTreeWidget::currentItemChanged, this, &SequenceTransfer::selectMapping);
    connect(replacement_, &QComboBox::activated, this, &SequenceTransfer::changeMapping);
}

void SequenceTransfer::setPackage(const SequencePackage& package, const QByteArray& bytes) {
    if (package.id != package_.id) {
        const QSignalBlocker block(select_);
        package_ = package;
        mappings_.clear();
        select_->clear();
        for (const auto& order : package.orders) {
            select_->addItem(tr("Order %1 · %2 steps · target %3").arg(select_->count() + 1).arg(order.nodes.size()).arg(order.target + 1));
        }
    }
    bytes_ = bytes;
    preview_->setPlainText(QString::fromUtf8(bytes_));
    showTask();
    showSteps();
}

void SequenceTransfer::showTask() {
    if (package_.id.isEmpty()) return;
    const auto title = tr("%1 · %2 bytes").arg(package_.source.id + " / " + package_.criterion).arg(bytes_.size());
    summary_->setToolTip(Qt::convertFromPlainText(title));
    if (!handoff_) return summary_->setText(title);
    QString criterion;
    QStringList scope;
    QStringList tests;
    for (const auto& item : handoff_->items) {
        if (item.kind == PackageItem::Criterion && item.id == package_.criterion) criterion = item.text;
        if (item.kind == PackageItem::Test) tests.append(tr("Test") + " · " + item.node);
        if (item.kind == PackageItem::Scope) {
            if (item.path.startsWith(u'!')) scope.append(tr("Protected") + " · " + item.path.mid(1));
            else scope.append(tr("Scope") + " · " + item.path);
        }
    }
    summary_->setText(criterion.size() > kDescription ? criterion.left(kDescription) + u'…' : criterion);
    QStringList lines{criterion, QString()};
    lines.append(scope);
    lines.append(tests);
    lines.append(QString());
    lines.append(title);
    task_->setPlainText(lines.join(u'\n'));
    if (!previews_->isTabEnabled(previews_->indexOf(task_))) {
        previews_->setTabEnabled(previews_->indexOf(task_), true);
        previews_->setCurrentWidget(task_);
    }
}

SequenceSample SequenceTransfer::source() const {
    return reports_.value(report_->currentIndex() - 1);
}

void SequenceTransfer::showReport() {
    nodes_ = source().nodeMap();
    replacement_->clear();
    replacement_->addItem(tr("No local match"));
    replacement_->addItems(nodes_.keys());
    showSteps();
}

void SequenceTransfer::showSteps() {
    if (busy_) return;
    if (!originalError_.isEmpty()) return warn(originalError_);
    if (!attachmentError_.isEmpty()) return warn(attachmentError_);
    const QSignalBlocker block(rows_);
    const int index = qMax(0, rows_->indexOfTopLevelItem(rows_->currentItem()));
    rows_->clear();
    link_ = {};
    const int selected = select_->currentIndex();
    if (selected < 0) return warn(tr("Choose or drop a sequence, optionally with its original handoff."));
    const auto& order = package_.orders.at(selected);
    const auto mapping = mappings_.value(report_->currentIndex());
    for (int i = 0; i < order.nodes.size(); ++i) {
        const auto& name = order.nodes.at(i);
        const auto local = mapping.value(name, nodes_.contains(name) ? name : QString());
        const auto step = QString::number(i + 1) + (i == order.target ? QStringLiteral(" ★") : QString());
        auto* row = new QTreeWidgetItem(rows_, {step, name, local.isEmpty() ? tr("No local match") : local});
        row->setData(2, Qt::UserRole, local);
        row->setToolTip(1, Qt::convertFromPlainText(name));
        row->setToolTip(2, Qt::convertFromPlainText(local));
    }
    rows_->setCurrentItem(rows_->topLevelItem(qMin(index, rows_->topLevelItemCount() - 1)));
    selectMapping();
    if (!handoff_) return warn(tr("Open the original handoff · %1").arg(package_.source.id));
    if (!runs_->available(source())) return warn(tr("Select a local run"));
    const auto mapped = mapSequence(order, mapping, QSet<QString>(nodes_.keyBegin(), nodes_.keyEnd()));
    if (!mapped) return warn(tr("Match each distinct name to a different case in this report."));
    link_ = {package_.source, package_.criterion, reference(package_), selected, order, *mapped, *mapped};
    for (auto& node : link_.local.nodes) node = nodes_.value(node);
    warn({});
    status_->setText(link_.variant(link_.local) ? tr("Local variant") : tr("Exact match"));
}

void SequenceTransfer::selectMapping() {
    auto* row = rows_->currentItem();
    replacement_->setEnabled(row && report_->currentIndex() > 0 && handoff_.has_value());
    if (!row) return;
    const auto name = row->data(2, Qt::UserRole).toString();
    replacement_->setCurrentIndex(name.isEmpty() ? 0 : replacement_->findText(name));
}

void SequenceTransfer::changeMapping() {
    auto* row = rows_->currentItem();
    if (!row || !replacement_->isEnabled()) return;
    auto& mapping = mappings_[report_->currentIndex()];
    const auto local = replacement_->currentIndex() > 0 ? replacement_->currentText() : QString();
    mapping.insert(row->text(1), local);
    showSteps();
}

void SequenceTransfer::prepare() {
    showSteps();
    if (!confirm_->isEnabled() || !link_.present() || runs_->busy() || !runs_->available(source())) return;
    setBusy(true);
    exchangeFile(this, [original = sourcePath_, attachment = attachmentPath_, root = project_, link = link_] {
        if (!original.isEmpty()) {
            const auto task = loadPackage(original, root);
            if (!task.package || reference(*task.package) != link.source) return 1;
        }
        const auto orders = decodeSequence(readCopy(attachment));
        return orders.package && reference(*orders.package) == link.attachment ? 0 : 2;
    }, [this](int changed) {
        setBusy(false);
        if (changed == 1) return warn(originalError_ = tr("Source changed · %1").arg(link_.source.id));
        if (changed == 2) return warn(attachmentError_ = tr("Source changed · %1").arg(link_.attachment.id));
        if (!cancelled_->load() && !runs_->busy() && runs_->available(source())) accept();
        else warn(tr("Local rerun required"));
    });
}


void CaseSequenceDialog::exportTrials() {
    const int session = selectedSession();
    if (!session) return message(tr("Select one to three trials."));
    SequenceTransfer dialog(this, runs_, session);
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    dialog.exec();
}

void CaseSequenceDialog::importTrial() {
    SequenceTransfer dialog(this, runs_, 0);
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) prepare(dialog.source(), dialog.link());
}

void CaseSequenceDialog::prepare(const SequenceSample& sample, const SequenceLink& link) {
    if (!link.present() || !link.local.valid() || !runs_->available(sample)) return;
    load(sample);
    link_ = link;
    editPlan(initial_ = link_.local);
    tabs_->setCurrentWidget(order_->parentWidget());
}

bool SequenceRuns::prepare(QWidget* parent, const HandoffPackage& source, const QString& criterion) {
    if (busy()) return false;
    SequenceTransfer dialog(parent, this, 0);
    if (auto* owner = qobject_cast<QDialog*>(parent)) connect(owner, &QDialog::finished, &dialog, &QDialog::reject);
    dialog.require(source, criterion);
    if (dialog.exec() != QDialog::Accepted || !available(dialog.source())) return false;
    open(dialog.source().console, -1);
    if (!dialog_) return false;
    dialog_->prepare(dialog.source(), dialog.link());
    return true;
}

}  // namespace je
