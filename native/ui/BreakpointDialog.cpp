#include "ui/BreakpointDialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>

namespace je {

BreakpointDialog::BreakpointDialog(const QString& location, const BreakpointOptions& options, QWidget* parent, Kind kind)
    : QDialog(parent), original_(options), condition_(new QLineEdit(this)), hitCondition_(new QLineEdit(this)), logMessage_(new QLineEdit(this)) {
    setWindowTitle(tr("Breakpoint at %1").arg(location));
    condition_->setText(options.condition);
    condition_->setPlaceholderText(tr("Python expression, e.g. count > 10"));
    hitCondition_->setText(options.hitCondition);
    hitCondition_->setPlaceholderText(tr("Stop on this hit, e.g. 5 or >= 3"));
    logMessage_->setText(options.logMessage);
    logMessage_->setPlaceholderText(tr("Print instead of stopping; {expression} is replaced"));
    auto* form = new QFormLayout;
    form->addRow(tr("Condition:"), condition_);
    form->addRow(tr("Hit count:"), hitCondition_);
    form->addRow(tr("Log message:"), logMessage_);
    auto* note = new QLabel(tr("A breakpoint with a log message prints it and does not suspend the program."), this);
    note->setWordWrap(true);
    form->setRowVisible(logMessage_, kind == Kind::Line);
    note->setVisible(kind == Kind::Line);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(note);
    layout->addWidget(buttons);
}

BreakpointOptions BreakpointDialog::options() const {
    BreakpointOptions result = original_;
    result.condition = condition_->text().trimmed();
    result.hitCondition = hitCondition_->text().trimmed();
    result.logMessage = logMessage_->text().trimmed();
    return result;
}

}  // namespace je
