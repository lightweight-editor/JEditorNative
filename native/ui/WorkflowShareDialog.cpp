#include "ui/WorkflowShareDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kWidth = 660;
constexpr int kHeight = 550;
constexpr int kSecondsPerMinute = 60;
constexpr int kFieldId = Qt::UserRole;
constexpr int kFieldText = kFieldId + 1;

QLabel* label(QWidget* parent, const QString& text) {
    auto* widget = new QLabel(text, parent);
    widget->setTextFormat(Qt::PlainText);
    widget->setWordWrap(true);
    return widget;
}

QPlainTextEdit* page(QTabWidget* tabs, const QString& name, const QString& title) {
    auto* widget = new QPlainTextEdit(tabs);
    widget->setObjectName(name);
    widget->setReadOnly(true);
    widget->setTabChangesFocus(true);
    widget->setAccessibleName(title);
    tabs->addTab(widget, title);
    return widget;
}

}  // namespace

WorkflowShareDialog::WorkflowShareDialog(const QString& projectRoot, const QString& runId, const QString& version, const QString& attemptId,
                                         const WorkflowStep& step, QWidget* parent)
    : QDialog(parent), project_(projectRoot), runId_(runId), summary_{workflowShareText(step.id), version, attemptId, {}}, expiry_(new QTimer(this)) {
    setWindowTitle(tr("Share a Workflow Step over MCP"));
    setObjectName(QStringLiteral("workflowShareDialog"));
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(label(this, tr("Any MCP client with read access to this project can see the selected items and report progress while this window is open. "
                                     "Review each line for private information.")));
    auto* projectRow = new QHBoxLayout;
    auto* folder = new QLineEdit(QDir::toNativeSeparators(project_), this);
    folder->setReadOnly(true);
    folder->setAccessibleName(tr("Project"));
    projectRow->addWidget(label(this, tr("Project")));
    projectRow->addWidget(folder, 1);
    layout->addLayout(projectRow);
    addFields(layout, step);
    tabs_ = new QTabWidget(this);
    preview_ = page(tabs_, QStringLiteral("workflowSharePreview"), tr("Client preview"));
    progress_ = page(tabs_, QStringLiteral("workflowShareProgress"), tr("Reported progress"));
    layout->addWidget(tabs_, 2);
    status_ = label(this, tr("Nothing is shared. Check the items to include."));
    status_->setObjectName(QStringLiteral("workflowShareStatus"));
    layout->addWidget(status_);
    addButtons(layout);
    expiry_->setSingleShot(true);
    expiry_->setTimerType(Qt::PreciseTimer);
    connect(expiry_, &QTimer::timeout, this, [this] { end(tr("Sharing expired.")); });
    connect(fields_, &QListWidget::itemChanged, this, &WorkflowShareDialog::preview);
    connect(duration_, &QComboBox::currentIndexChanged, this, &WorkflowShareDialog::preview);
    preview();
    fields_->setFocus(Qt::OtherFocusReason);
    resize(kWidth, kHeight);
}

WorkflowShareDialog::~WorkflowShareDialog() {
    if (share_) share_->revoke();
}

void WorkflowShareDialog::hideEvent(QHideEvent* event) {
    end(tr("Sharing stopped."));
    QDialog::hideEvent(event);
}

QString WorkflowShareDialog::itemName(const QString& id) const {
    return id == "@goal" ? tr("Goal") : id;
}

void WorkflowShareDialog::addField(const QString& id, const QString& text) {
    const auto key = workflowShareText(id);
    const auto clean = key.isEmpty() ? QString() : workflowShareText(text);
    const auto visible = clean.isEmpty() ? tr("Withheld because the text may include a secret, local path or invalid characters.")
                                         : tr("%1  •  %2").arg(itemName(key), clean);
    auto* item = new QListWidgetItem(visible, fields_);
    item->setData(kFieldId, key);
    item->setData(kFieldText, clean);
    item->setFlags(clean.isEmpty() ? Qt::ItemFlags{} : Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    item->setCheckState(Qt::Unchecked);
}

void WorkflowShareDialog::addFields(QVBoxLayout* layout, const WorkflowStep& step) {
    fields_ = new QListWidget(this);
    fields_->setObjectName(QStringLiteral("workflowShareFields"));
    fields_->setAccessibleName(tr("Select workflow items to share"));
    fields_->setWordWrap(true);
    fields_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    addField(QStringLiteral("@goal"), step.goal);
    if (const auto* handoff = step.handoff()) {
        for (const auto& criterion : handoff->criteria) addField(criterion.id, criterion.text);
    }
    layout->addWidget(fields_, 2);
    auto* options = new QHBoxLayout;
    duration_ = new QComboBox(this);
    duration_->setObjectName(QStringLiteral("workflowShareDuration"));
    duration_->setAccessibleName(tr("Sharing duration"));
    for (const auto minutes : {5, 15, 30, WorkflowShare::kMaxMinutes}) {
        duration_->addItem(tr("%1 min").arg(minutes), minutes);
    }
    options->addWidget(label(this, tr("Share for")));
    options->addWidget(duration_);
    options->addStretch();
    refresh_ = new QPushButton(tr("Refresh Progress"), this);
    refresh_->setObjectName(QStringLiteral("workflowShareRefresh"));
    refresh_->setEnabled(false);
    refresh_->setAutoDefault(false);
    connect(refresh_, &QPushButton::clicked, this, &WorkflowShareDialog::refresh);
    options->addWidget(refresh_);
    layout->addLayout(options);
}

void WorkflowShareDialog::addButtons(QVBoxLayout* layout) {
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    start_ = buttons->addButton(tr("Share Selected Items"), QDialogButtonBox::ActionRole);
    start_->setObjectName(QStringLiteral("workflowShareStart"));
    start_->setAutoDefault(false);
    revoke_ = buttons->addButton(tr("Stop Sharing"), QDialogButtonBox::ActionRole);
    revoke_->setObjectName(QStringLiteral("workflowShareRevoke"));
    revoke_->setAutoDefault(false);
    revoke_->setEnabled(false);
    buttons->button(QDialogButtonBox::Close)->setDefault(true);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(start_, &QPushButton::clicked, this, &WorkflowShareDialog::start);
    connect(revoke_, &QPushButton::clicked, this, [this] { end(tr("Sharing stopped.")); });
    layout->addWidget(buttons);
}

void WorkflowShareDialog::preview() {
    if (revoke_->isEnabled()) return;
    summary_.items.clear();
    QStringList lines{tr("Step ID %1").arg(summary_.stepId), tr("Version %1").arg(summary_.version), tr("Attempt %1").arg(summary_.attemptId),
                      tr("Clients also receive a new share ID, the expiry time and each item's report revision."), QString()};
    for (int index = 0; index < fields_->count(); ++index) {
        const auto* row = fields_->item(index);
        if (row->checkState() != Qt::Checked || !(row->flags() & Qt::ItemIsEnabled)) continue;
        const auto id = row->data(kFieldId).toString();
        const auto text = row->data(kFieldText).toString();
        summary_.items.append({id, text});
        lines.append(tr("%1  •  %2").arg(id, text));
    }
    preview_->setPlainText(lines.join(u'\n'));
    tabs_->setCurrentWidget(preview_);
    start_->setEnabled(!summary_.stepId.isEmpty() && !summary_.items.isEmpty());
}

void WorkflowShareDialog::start() {
    if (!start_->isEnabled()) return;
    fields_->setEnabled(false);
    duration_->setEnabled(false);
    start_->setEnabled(false);
    revoke_->setEnabled(true);
    progress_->clear();
    status_->setText(tr("Preparing the selected items…"));
    const auto expires = QDateTime::currentDateTimeUtc().addSecs(kSecondsPerMinute * duration_->currentData().toInt());
    auto* watcher = new QFutureWatcher<std::shared_ptr<WorkflowShare>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, expires, generation = ++generation_] {
        watcher->deleteLater();
        if (generation_ != generation || !isVisible()) return;
        share_ = watcher->result();
        if (!share_ || !share_->activate()) {
            end(tr("Could not share. Check project access, close any other share for this project and retry."));
            return;
        }
        expiry_->start(static_cast<int>(QDateTime::currentDateTimeUtc().msecsTo(expires)));
        const auto until = expires.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        status_->setText(tr("Sharing until %1. Reports are for review only and cannot satisfy a workflow step.").arg(until));
        refresh_->setEnabled(true);
        progress_->setPlainText(tr("Choose Refresh Progress to read reports from MCP clients."));
        tabs_->setCurrentWidget(progress_);
    });
    watcher->setFuture(QtConcurrent::run(&WorkflowShare::prepare, project_, runId_, summary_, expires));
}

void WorkflowShareDialog::end(const QString& reason) {
    ++generation_;
    if (share_) share_->revoke();
    share_.reset();
    expiry_->stop();
    revoke_->setEnabled(false);
    refresh_->setEnabled(false);
    fields_->setEnabled(true);
    duration_->setEnabled(true);
    const QSignalBlocker block(fields_);
    for (int index = 0; index < fields_->count(); ++index) fields_->item(index)->setCheckState(Qt::Unchecked);
    progress_->clear();
    preview();
    status_->setText(reason);
}

void WorkflowShareDialog::refresh() {
    if (!share_ || !refresh_->isEnabled()) return;
    refresh_->setEnabled(false);
    auto* watcher = new QFutureWatcher<std::optional<QList<WorkflowProgress>>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation = generation_] {
        watcher->deleteLater();
        if (generation != generation_) return;
        const auto rows = watcher->result();
        if (!rows) {
            end(tr("The share is no longer available. Check access and share again if needed."));
            return;
        }
        QStringList lines;
        for (const auto& row : *rows) {
            const auto state = row.status == "working" ? tr("Working") : row.status == "blocked" ? tr("Blocked") : tr("Ready for review");
            lines.append(tr("%1  •  %2  •  Report %3").arg(itemName(row.itemId), state).arg(row.revision));
            if (!row.note.isEmpty()) lines.append(row.note);
            lines.append(QString());
        }
        progress_->setPlainText(lines.isEmpty() ? tr("No progress reported yet.") : lines.join(u'\n'));
        tabs_->setCurrentWidget(progress_);
        refresh_->setEnabled(true);
    });
    watcher->setFuture(QtConcurrent::run([share = share_] { return share->progress(); }));
}

}  // namespace je
