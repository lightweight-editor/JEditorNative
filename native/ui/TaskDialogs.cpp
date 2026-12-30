#include "ui/TasksPanel.h"

#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTextDocument>
#include <QUuid>

namespace je {
namespace {

constexpr int kDialogWidth = 410;
constexpr int kDetailsHeight = 100;
constexpr int kMinuteMs = 60000;
constexpr int kMinutesInDay = 24 * 60;
constexpr int kDefaultMinutes = 15;

QString newId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QPushButton* addButtons(QDialog* dialog, QFormLayout* form) {
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    dialog->resize(scaled(kDialogWidth), dialog->sizeHint().height());
    return buttons->button(QDialogButtonBox::Ok);
}

}  // namespace

void TasksPanel::trackDialog(QDialog* dialog) {
    dialog_ = dialog;
    dialog->setModal(false);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::finished, this, [this, dialog] {
        if (dialog_ == dialog) {
            dialog_.clear();
            updateActions();
        }
    });
    updateActions();
    dialog->show();
}

void TasksPanel::editTask(bool create) {
    const auto* task = create ? nullptr : selected();
    if ((!create && !task) || dialog_) {
        return;
    }
    const auto id = task ? task->id : newId();
    const auto location = currentPlace_();
    auto* dialog = new QDialog(this);
    dialog->setObjectName("taskEditor");
    dialog->setWindowTitle(create ? tr("New Task") : tr("Edit Task"));
    auto* form = new QFormLayout(dialog);
    auto* title = new QLineEdit(task ? task->title : QString{}, dialog);
    title->setObjectName("taskTitle");
    title->setMaxLength(ProjectTasks::kMaxTitle);
    auto* status = new QComboBox(dialog);
    status->setObjectName("taskStatus");
    status->addItems(statuses());
    status->setCurrentIndex(task ? static_cast<int>(task->status) : 0);
    auto* details = new QPlainTextEdit(task ? task->details : QString{}, dialog);
    details->setMaximumHeight(scaled(kDetailsHeight));
    form->addRow(tr("Title"), title);
    form->addRow(tr("Status"), status);
    form->addRow(tr("Details"), details);
    auto* capture = new QCheckBox(tr("Remember the current file and caret"), dialog);
    capture->setChecked(create && !location.path.isEmpty());
    capture->setVisible(capture->isChecked());
    if (capture->isChecked()) {
        form->addRow(capture);
    }
    auto* save = addButtons(dialog, form);
    const auto validate = [save, title, details] {
        save->setEnabled(!title->text().trimmed().isEmpty() && details->document()->characterCount() - 1 <= ProjectTasks::kMaxDetails);
    };
    connect(title, &QLineEdit::textChanged, dialog, validate);
    connect(details, &QPlainTextEdit::textChanged, dialog, validate);
    validate();
    connect(dialog, &QDialog::accepted, this, [=, this] {
        if (dialog_ != dialog || !save->isEnabled()) {
            return;
        }
        const auto state = static_cast<TaskStatus>(status->currentIndex());
        if (id == tracker_->runningId() && state != TaskStatus::InProgress) {
            tracker_->pause();
        }
        selectAfterChange(id);
        tracker_->change([create, id, name = title->text(), text = details->toPlainText(), state,
                          remember = capture->isChecked(), root = tracker_->project(), location](ProjectTasks& tasks) {
            if (create) {
                return tasks.add(id, name, text, state, remember ? captureTaskLocation(root, location) : NavigationPoint{});
            }
            return tasks.edit(id, name, text, state);
        });
    });
    trackDialog(dialog);
    title->setFocus();
}

void TasksPanel::addTime() {
    const auto* task = selected();
    if (!task || dialog_) {
        return;
    }
    auto* dialog = new QDialog(this);
    dialog->setObjectName("timeEditor");
    dialog->setWindowTitle(tr("Add Time"));
    auto* form = new QFormLayout(dialog);
    auto* start = new QDateTimeEdit(QDateTime::currentDateTime(), dialog);
    start->setCalendarPopup(true);
    start->setMinimumDate(QDate(1970, 1, 2));
    auto* minutes = new QSpinBox(dialog);
    minutes->setRange(1, kMinutesInDay);
    minutes->setValue(kDefaultMinutes);
    auto* note = new QLineEdit(dialog);
    note->setMaxLength(ProjectTasks::kMaxNote);
    form->addRow(tr("Started"), start);
    form->addRow(tr("Minutes"), minutes);
    form->addRow(tr("Note"), note);
    addButtons(dialog, form);
    connect(dialog, &QDialog::accepted, this, [this, dialog, start, minutes, note, id = task->id] {
        if (dialog_ == dialog) {
            const TimeEntry entry{newId(), start->dateTime().toMSecsSinceEpoch(), minutes->value() * kMinuteMs, true, note->text()};
            tracker_->change([id, entry](ProjectTasks& tasks) { return tasks.record(id, entry); });
        }
    });
    trackDialog(dialog);
    minutes->setFocus();
    minutes->selectAll();
}

void TasksPanel::remove(bool entry) {
    const auto* task = selected();
    if (!task || dialog_) {
        return;
    }
    auto* confirm = new QMessageBox(QMessageBox::Question, entry ? tr("Delete Entry") : tr("Delete Task"),
                                    entry ? tr("Delete this time entry?") : tr("Delete %1 and its time entries?").arg(task->title),
                                    QMessageBox::Yes | QMessageBox::Cancel, this);
    confirm->setTextFormat(Qt::PlainText);
    confirm->setDefaultButton(QMessageBox::Cancel);
    connect(confirm, &QDialog::finished, this, [this, confirm, id = task->id, entry, row = selectedEntry()](int result) {
        if (dialog_ == confirm && result == QMessageBox::Yes) {
            tracker_->change([id, entry, row](ProjectTasks& tasks) {
                return entry ? tasks.removeEntry(id, row) : tasks.remove(id);
            });
        }
    });
    trackDialog(confirm);
}

void TasksPanel::exportTime() {
    auto* dialog = new QFileDialog(this, tr("Export Time Report"), QString{}, tr("CSV files (*.csv)"));
    dialog->setAcceptMode(QFileDialog::AcceptSave);
    dialog->setDefaultSuffix("csv");
    dialog->selectFile("time.csv");
    connect(dialog, &QFileDialog::fileSelected, this, [this, dialog](const QString& path) {
        if (dialog_ == dialog) {
            tracker_->exportCsv(path);
        }
    });
    trackDialog(dialog);
}

}  // namespace je
