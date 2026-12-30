#include "ui/TasksPanel.h"

#include "core/FileIndex.h"
#include "ui/ElidingLabel.h"
#include "ui/UiMetrics.h"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QHeaderView>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableView>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <utility>

namespace je {

namespace {

constexpr int kNarrowPanel = 620;
constexpr int kTimeWidth = 92;
constexpr int kStatusWidth = 118;
constexpr int kDateWidth = 146;
constexpr qint64 kSecondMs = 1000;
constexpr int kMinute = 60;
constexpr int kHour = 60 * kMinute;
constexpr int kTimeColumn = 2;

QString duration(qint64 ms) {
    const auto seconds = ms / kSecondMs;
    return QStringLiteral("%1:%2:%3").arg(seconds / kHour, 2, 10, u'0')
        .arg(seconds / kMinute % kMinute, 2, 10, u'0').arg(seconds % kMinute, 2, 10, u'0');
}

}  // namespace

class TimeEntries final : public QAbstractTableModel {
public:
    explicit TimeEntries(QObject* parent) : QAbstractTableModel(parent) {}

    void setEntries(const QList<TimeEntry>& entries) {
        beginResetModel();
        entries_ = entries;
        endResetModel();
    }
    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(entries_.size());
    }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 4; }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole && role != Qt::UserRole)) {
            return {};
        }
        const auto& entry = entries_.at(entries_.size() - 1 - index.row());
        if (role == Qt::UserRole) {
            return entry.id;
        }
        switch (index.column()) {
        case 0: return QLocale().toString(QDateTime::fromMSecsSinceEpoch(entry.startedMs), QLocale::ShortFormat);
        case 1: return duration(entry.durationMs);
        case 2: return entry.manual ? tr("Manual") : tr("Timer");
        default: return role == Qt::ToolTipRole ? entry.note.toHtmlEscaped() : entry.note;
        }
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return {};
        }
        const QStringList titles{tr("Started"), tr("Duration"), tr("Source"), tr("Note")};
        return titles.value(section);
    }

private:
    QList<TimeEntry> entries_;
};

TasksPanel::TasksPanel(FileIndex* index, std::function<NavigationPoint()> currentPlace, QWidget* parent)
    : QWidget(parent), tracker_(new TaskTracker(this)), currentPlace_(std::move(currentPlace)) {
    setObjectName("tasksPanel");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(scaled(6), scaled(4), scaled(6), scaled(4));
    layout->setSpacing(scaled(4));
    auto* top = new QHBoxLayout;
    filter_ = new QLineEdit(this);
    filter_->setObjectName("taskFilter");
    filter_->setPlaceholderText(tr("Filter tasks…"));
    filter_->setClearButtonEnabled(true);
    status_ = new QComboBox(this);
    status_->setObjectName("statusFilter");
    status_->addItem(tr("All statuses"));
    status_->addItems(statuses());
    total_ = new ElidingLabel(this);
    total_->setObjectName("taskTotal");
    top->addWidget(filter_, 1);
    top->addWidget(status_);
    top->addWidget(total_);
    layout->addLayout(top);
    layout->addWidget(makeToolbar());
    splitter_ = new QSplitter(this);
    splitter_->addWidget(makeList());
    splitter_->addWidget(makeEntries());
    splitter_->setChildrenCollapsible(false);
    layout->addWidget(splitter_, 1);
    notice_ = new ElidingLabel(this);
    layout->addWidget(notice_);
    setFocusProxy(list_);
    connect(filter_, &QLineEdit::textChanged, this, &TasksPanel::filter);
    connect(status_, &QComboBox::currentIndexChanged, this, &TasksPanel::filter);
    connect(tracker_, &TaskTracker::changed, this, &TasksPanel::rebuild);
    connect(tracker_, &TaskTracker::busyChanged, this, &TasksPanel::updateActions);
    connect(tracker_, &TaskTracker::timerChanged, this, &TasksPanel::updateTime);
    connect(tracker_, &TaskTracker::message, this, &TasksPanel::setMessage);
    connect(tracker_, &TaskTracker::locationReady, this, &TasksPanel::locationRequested);
    connect(index, &FileIndex::projectChanged, this, [this, index] { setProject(index->root()); });
    setProject(index->root());
}

QStringList TasksPanel::statuses() {
    return {tr("Open"), tr("In progress"), tr("Done")};
}

QToolBar* TasksPanel::makeToolbar() {
    auto* bar = new QToolBar(this);
    bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    bar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    const auto add = [bar](const QString& id, const QString& text, auto slot) {
        auto* action = bar->addAction(text, slot);
        action->setObjectName(id);
        return action;
    };
    create_ = add("newTask", tr("New Task…"), [this] { editTask(true); });
    edit_ = add("editTask", tr("Edit…"), [this] { editTask(false); });
    bar->addSeparator();
    toggle_ = add("toggleTaskTimer", tr("Start"), [this] {
        if (auto* task = selected()) {
            tracker_->toggle(task->id);
        }
    });
    manual_ = add("addTaskTime", tr("Add Time…"), [this] { addTime(); });
    bar->addSeparator();
    restore_ = add("restoreTaskLocation", tr("Go to File"), [this] {
        if (auto* task = selected()) {
            tracker_->restore(task->context);
        }
    });
    capture_ = add("captureTaskLocation", tr("Save Location"), [this] {
        if (auto* task = selected()) {
            tracker_->change([id = task->id, root = tracker_->project(), point = currentPlace_()](ProjectTasks& tasks) {
                return tasks.setLocation(id, captureTaskLocation(root, point));
            });
        }
    });
    export_ = add("exportTaskTime", tr("Export CSV…"), [this] { exportTime(); });
    reload_ = add("reloadTasks", tr("Reload"), [this] { tracker_->reload(); });
    bar->addSeparator();
    removeTime_ = add("removeTaskTime", tr("Delete Entry…"), [this] { remove(true); });
    removeTask_ = add("removeTask", tr("Delete Task…"), [this] { remove(false); });
    return bar;
}

QWidget* TasksPanel::makeList() {
    list_ = new QTreeWidget(this);
    list_->setObjectName("taskList");
    list_->setHeaderLabels({tr("Task"), tr("Status"), tr("Time")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->setColumnWidth(1, scaled(kStatusWidth));
    list_->setColumnWidth(kTimeColumn, scaled(kTimeWidth));
    connect(list_, &QTreeWidget::currentItemChanged, this, &TasksPanel::showSelection);
    connect(list_, &QTreeWidget::itemActivated, this, [this] {
        if (restore_->isEnabled()) {
            restore_->trigger();
        } else {
            edit_->trigger();
        }
    });
    return list_;
}

QWidget* TasksPanel::makeEntries() {
    auto* view = new QWidget(this);
    auto* layout = new QVBoxLayout(view);
    layout->setContentsMargins(0, 0, 0, 0);
    details_ = new ElidingLabel(view);
    layout->addWidget(details_);
    time_ = new QTableView(view);
    time_->setObjectName("timeEntries");
    entries_ = new TimeEntries(time_);
    time_->setModel(entries_);
    time_->setSelectionBehavior(QAbstractItemView::SelectRows);
    time_->setSelectionMode(QAbstractItemView::SingleSelection);
    time_->setShowGrid(false);
    time_->verticalHeader()->hide();
    time_->horizontalHeader()->setStretchLastSection(true);
    time_->setColumnWidth(0, scaled(kDateWidth));
    time_->setColumnWidth(1, scaled(kTimeWidth));
    time_->setColumnWidth(2, scaled(kTimeWidth));
    layout->addWidget(time_, 1);
    connect(time_->selectionModel(), &QItemSelectionModel::currentChanged, this, &TasksPanel::updateActions);
    return view;
}

void TasksPanel::setProject(const QString& root) {
    if (dialog_) {
        dialog_->reject();
    }
    filter_->clear();
    status_->setCurrentIndex(0);
    nextSelection_.clear();
    tracker_->setProject(root);
    setMessage(root.isEmpty() ? tr("Open a project to track tasks and time.") : QString{});
    updateActions();
}

void TasksPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    splitter_->setOrientation(width() < scaled(kNarrowPanel) ? Qt::Vertical : Qt::Horizontal);
}

void TasksPanel::setMessage(const QString& text) {
    notice_->setText(text);
    notice_->setToolTip(text.toHtmlEscaped());
    notice_->setVisible(!text.isEmpty());
}

const ProjectTask* TasksPanel::selected() const {
    auto* row = list_->currentItem();
    if (!row || row->isHidden()) {
        return nullptr;
    }
    const int i = list_->indexOfTopLevelItem(row);
    const auto& items = tracker_->tasks().items();
    return i >= 0 && i < items.size() ? &items.at(i) : nullptr;
}

QString TasksPanel::selectedEntry() const {
    return time_->currentIndex().data(Qt::UserRole).toString();
}

void TasksPanel::rebuild() {
    const QSignalBlocker blocked(list_);
    const auto previous = list_->currentItem() ? list_->currentItem()->data(0, Qt::UserRole).toString() : QString{};
    const auto focus = nextSelection_.isEmpty() ? previous : std::exchange(nextSelection_, QString{});
    const auto states = statuses();
    list_->clear();
    for (const auto& task : tracker_->tasks().items()) {
        auto* row = new QTreeWidgetItem(list_, {task.title, states.at(static_cast<int>(task.status)), duration(task.totalMs)});
        row->setData(0, Qt::UserRole, task.id);
        row->setToolTip(0, task.title.toHtmlEscaped());
        if (task.id == focus) {
            list_->setCurrentItem(row);
        }
    }
    setMessage({});
    filter();
}

void TasksPanel::filter() {
    const QSignalBlocker blocked(list_);
    const auto query = filter_->text().trimmed();
    const int state = status_->currentIndex() - 1;
    const auto& tasks = tracker_->tasks().items();
    QTreeWidgetItem* first = nullptr;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        const auto& task = tasks.at(i);
        auto* row = list_->topLevelItem(i);
        row->setHidden((state >= 0 && state != static_cast<int>(task.status))
                       || (!task.title.contains(query, Qt::CaseInsensitive) && !task.details.contains(query, Qt::CaseInsensitive)));
        if (!first && !row->isHidden()) {
            first = row;
        }
    }
    if (!selected()) {
        list_->setCurrentItem(first);
    }
    showSelection();
}

void TasksPanel::selectAfterChange(const QString& id) {
    filter_->clear();
    status_->setCurrentIndex(0);
    nextSelection_ = id;
}

void TasksPanel::selectRunningTask() {
    const int index = tracker_->tasks().indexOf(tracker_->runningId());
    if (index >= 0) {
        filter_->clear();
        status_->setCurrentIndex(0);
        list_->setCurrentItem(list_->topLevelItem(index));
        list_->setFocus();
    }
}

void TasksPanel::showSelection() {
    const auto* task = selected();
    entries_->setEntries(task ? task->entries : QList<TimeEntry>{});
    QString text;
    if (task) {
        const auto& context = task->context;
        if (!context.path.isEmpty()) {
            text = tr("%1, line %2").arg(context.path).arg(context.line + 1);
        }
        if (!task->details.isEmpty()) {
            text += (text.isEmpty() ? QString{} : QStringLiteral("  ·  ")) + task->details.simplified();
        }
    }
    details_->setText(text);
    details_->setToolTip(text.toHtmlEscaped());
    details_->setVisible(!text.isEmpty());
    updateTime();
}

void TasksPanel::updateTime() {
    const auto& tasks = tracker_->tasks();
    const auto extra = tracker_->unsavedMs();
    const int running = tasks.indexOf(tracker_->runningId());
    if (running >= 0) {
        const auto& task = tasks.items().at(running);
        const auto elapsed = duration(task.totalMs + extra);
        list_->topLevelItem(running)->setText(kTimeColumn, elapsed);
        emit timerUpdated(elapsed, task.title);
    } else {
        emit timerUpdated({}, {});
    }
    total_->setText(tr("Total %1").arg(duration(tasks.totalMs() + extra)));
    updateActions();
}

void TasksPanel::updateActions() {
    const bool canEdit = tracker_->ready() && !tracker_->busy() && !dialog_;
    const auto* task = selected();
    const bool running = task && task->id == tracker_->runningId();
    create_->setEnabled(canEdit);
    edit_->setEnabled(canEdit && task);
    manual_->setEnabled(canEdit && task);
    capture_->setEnabled(canEdit && task);
    restore_->setEnabled(canEdit && task && !task->context.path.isEmpty());
    toggle_->setEnabled(canEdit && task && task->status != TaskStatus::Done);
    toggle_->setText(running ? tr("Pause") : tr("Start"));
    export_->setEnabled(canEdit && !tracker_->tasks().items().isEmpty());
    reload_->setEnabled(!tracker_->busy() && !tracker_->project().isEmpty() && !dialog_);
    removeTask_->setEnabled(canEdit && task && !running);
    removeTime_->setEnabled(removeTask_->isEnabled() && !selectedEntry().isEmpty());
}

}  // namespace je
