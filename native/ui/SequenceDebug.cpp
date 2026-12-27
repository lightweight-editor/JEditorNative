#include "ui/SequenceRuns.h"

#include "ui/CaseSequenceDialog.h"
#include "ui/SharedDebug.h"
#include "ui/TestsPanel.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFutureWatcher>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {
namespace {

constexpr int kMaxLine = 10000000;

int suggestedLine(const SequenceTrial& trial, const QString& node, int occurrence) {
    for (int i = 0; i < trial.sequence.steps.size(); ++i) {
        const auto& step = trial.sequence.steps.at(i);
        if (node != step.node || step.occurrence != occurrence) continue;
        const auto point = trial.evidence.value(i);
        if (point.failureLine >= 0 && point.failureFile == node.section("::", 0, 0)) return point.failureLine;
        return qMax(0, point.line);
    }
    return 0;
}

}  // namespace

bool SequenceRuns::debugAvailable() const {
    return !busy() && panel_->sharedDebug_ && !panel_->sharedDebug_->isActive() && !panel_->sharedDebug_->clientControls()
           && !(panel_->unsaved_ && panel_->unsaved_());
}

void SequenceRuns::debug(const SequenceSample& source, const SequencePlan& plan) {
    if (!dialog_ || !available(source) || !source.contains(plan)) return;
    auto* view = new QDialog(dialog_);
    view->setObjectName("sequenceDebugPreview");
    view->setAttribute(Qt::WA_DeleteOnClose);
    view->setWindowTitle(tr("Debug sequence…"));
    view->resize(scaled(650), scaled(430));
    auto* layout = new QVBoxLayout(view);
    auto* debugger = panel_->sharedDebug_.data();
    const auto controller = debugger && debugger->clientControls() ? tr("Client controls the debugger") : tr("Local control");
    layout->addWidget(new QLabel(controller + QStringLiteral(" · ") + tr("Target step %1").arg(plan.target + 1)));
    auto* order = new QPlainTextEdit;
    order->setReadOnly(true);
    auto* step = new QComboBox;
    step->setObjectName("sequenceBreakStep");
    step->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    QHash<QString, int> occurrences;
    for (int i = 0; i < plan.nodes.size(); ++i) {
        const auto name = QStringLiteral("%1 · %2").arg(i + 1).arg(plan.nodes.at(i));
        order->appendPlainText(name);
        step->addItem(name, suggestedLine(source.trial, plan.nodes.at(i), ++occurrences[plan.nodes.at(i)]));
    }
    order->appendPlainText(options(source));
    layout->addWidget(order);
    auto* location = new QHBoxLayout;
    layout->addLayout(location);
    location->addWidget(new QLabel(tr("Breakpoint")));
    location->addWidget(step, 1);
    auto* line = new QSpinBox;
    line->setRange(1, kMaxLine);
    line->setObjectName("sequenceBreakLine");
    location->addWidget(line);
    connect(step, &QComboBox::currentIndexChanged, view, [=] { line->setValue(step->currentData().toInt() + 1); });
    step->setCurrentIndex(plan.target);
    line->setValue(step->currentData().toInt() + 1);
    auto* notice = new QLabel(tr("Debugger stops do not verify a fix. Run the trial again after debugging."));
    notice->setWordWrap(true);
    layout->addWidget(notice);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* start = buttons->addButton(tr("Debug"), QDialogButtonBox::ActionRole);
    start->setObjectName("sequenceDebugStart");
    start->setEnabled(debugAvailable());
    if (!start->isEnabled()) notice->setText(tr("Save changes and finish the current debug session first."));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, view, &QDialog::reject);
    connect(start, &QPushButton::clicked, view, [=, this] {
        if (!start->isEnabled()) return;
        for (QWidget* control : QList<QWidget*>{start, step, line}) control->setEnabled(false);
        launchDebug(view, source, plan, step->currentIndex(), line->value() - 1, notice);
    });
    if (debugger) connect(debugger, &SharedDebug::controlChanged, view, &QDialog::reject);
    connect(dialog_, &QDialog::finished, view, &QDialog::reject);
    view->open();
}

void SequenceRuns::launchDebug(QDialog* view, const SequenceSample& source, const SequencePlan& plan,
                               int step, int line, QLabel* notice) {
    if (!view->isVisible() || !debugAvailable() || !available(source)) return view->reject();
    notice->setText(tr("Checking…"));
    auto* check = new QFutureWatcher<bool>(view);
    connect(check, &QFutureWatcherBase::finished, view, [=, this] {
        if (!view->isVisible()) return;
        if (!check->result()) return notice->setText(tr("Invalid integration test list"));
        panel_->sample(view, [=, this](const QString& tree) {
            if (!view->isVisible()) return;
            if (tree.isEmpty() || (!source.trial.tree.isEmpty() && source.trial.tree != tree)
                || !available(source) || !debugAvailable()) {
                notice->setText(tr("Local rerun required"));
                return;
            }
            auto command = source.console->command_;
            const QDir dir(command.workingDirectory);
            for (const auto& node : plan.nodes) {
                const auto file = node.section("::", 0, 0);
                command.orderedCases << dir.absoluteFilePath(file) + node.mid(file.size());
            }
            command.targetCase = plan.target;
            const auto prefix = pytestPrefix(command.arguments);
            command.arguments = prefix + pytestSelectionOptions(command.arguments, prefix.size()) + command.orderedCases;
            const auto path = dir.absoluteFilePath(plan.nodes.at(step).section("::", 0, 0));
            view->accept();
            emit panel_->debugLineRequested(command, path, line);
        });
    });
    check->setFuture(QtConcurrent::run(testFilesInside, source.root, source.directory, plan.nodes));
}

}  // namespace je
