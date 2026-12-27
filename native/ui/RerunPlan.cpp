#include "ui/TestsPanel.h"

#include "ui/SharedDebug.h"

#include <QDir>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

void TestsPanel::setSharedDebug(SharedDebug* debug) {
    sharedDebug_ = debug;
}

void TestsPanel::previewDebug(QDialog* view, int group, const QString& id) {
    const auto run = handoffs_.value(group);
    const auto failure = run.evidence.value(id).current;
    if (!sharedDebug_ || !run.console || failure.state != TargetObservation::State::Failed || !validTestNode(id)
        || failure.session != run.console->session_ || run.console->isRunning()) {
        return;
    }
    auto* dialog = new QDialog(view);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Debug failure"));
    auto* layout = new QVBoxLayout(dialog);
    auto* status = new QLabel(dialog);
    status->setTextFormat(Qt::PlainText);
    const auto controller = sharedDebug_->clientControls() ? tr("Client controls the debugger") : tr("Local control");
    status->setText(id + u'\n' + run.console->windowTitle() + QStringLiteral(" · ") + controller);
    layout->addWidget(status);
    auto* file = new QComboBox(dialog);
    if (failure.failureLine >= 0 && validTestNode(failure.failurePath + QStringLiteral("::location"))) {
        file->addItem(failure.failurePath, failure.failureLine + 1);
    }
    file->addItem(id.section(QStringLiteral("::"), 0, 0), failure.definitionLine + 1);
    auto* line = new QSpinBox(dialog);
    constexpr int kLineLimit = 10000000;
    line->setRange(1, kLineLimit);
    line->setPrefix(tr("Breakpoint") + u' ');
    line->setValue(file->currentData().toInt());
    connect(file, &QComboBox::currentIndexChanged, line, [=] { line->setValue(file->currentData().toInt()); });
    auto* name = new QLineEdit(dialog);
    name->setPlaceholderText(tr("Variable"));
    auto* type = new QLineEdit(dialog);
    type->setPlaceholderText(tr("Type"));
    auto* value = new QLineEdit(dialog);
    value->setPlaceholderText(tr("Expected"));
    auto* op = new QComboBox(dialog);
    op->addItems({QStringLiteral("=="), QStringLiteral("!=")});
    layout->addWidget(file);
    layout->addWidget(line);
    layout->addWidget(name);
    layout->addWidget(type);
    layout->addWidget(op);
    layout->addWidget(value);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    layout->addWidget(box);
    auto* debug = box->addButton(tr("Debug failure"), QDialogButtonBox::ActionRole);
    debug->setEnabled(!sharedDebug_->isActive() && !failure.tree.isEmpty());
    if (failure.tree.isEmpty()) {
        status->setText(status->text() + u'\n' + tr("Local rerun required"));
    }
    connect(box, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(sharedDebug_, &SharedDebug::controlChanged, dialog, &QDialog::reject);
    connect(debug, &QPushButton::clicked, dialog, [=, this] {
        dialog->accept();
        launchFailure(view, group, id, file->currentText(), line->value() - 1,
                      {name->text(), type->text(), value->text(), op->currentText()}, failure);
    });
    dialog->show();
}

void TestsPanel::launchFailure(QDialog* view, int group, const QString& id, const QString& file, int line,
                               const DebugExpectation& expected, const TargetObservation& failure) {
    const auto run = handoffs_.value(group);
    auto* check = new QFutureWatcher<bool>(view);
    connect(check, &QFutureWatcherBase::finished, view, [=, this] {
        check->deleteLater();
        if (!check->result() || !view->isVisible()) {
            return;
        }
        sample(view, [=, this](const QString& tree) {
            const auto current = handoffs_.value(group);
            if (!sharedDebug_ || sharedDebug_->isActive() || !view->isVisible() || tree.isEmpty() || tree != failure.tree
                || !current.console || current.console->isRunning() || current.console->session_ != failure.session
                || (unsaved_ && unsaved_()) || !sameLocalCommand(current.command, current.console->command_)) {
                return;
            }
            auto command = current.command;
            const auto dir = QDir(command.workingDirectory);
            command.arguments = singleTestArguments(command.arguments, dir.absoluteFilePath(id));
            emit debugLineRequested(command, dir.absoluteFilePath(file), line);
            if (sharedDebug_) {
                sharedDebug_->setExpectation(expected);
            }
        });
    });
    check->setFuture(QtConcurrent::run(testFilesInside, integrationRoot(run.command), run.command.workingDirectory,
                                      QStringList{id, file + QStringLiteral("::location")}));
}

QString TestsPanel::reportNode(const TestConsole& console, const QString& projectId) const {
    const auto root = integrationRoot(console.command_);
    if (root.isEmpty() || !validTestNode(projectId)) {
        return {};
    }
    const auto path = projectId.section(QStringLiteral("::"), 0, 0);
    const auto file = QDir(console.command_.workingDirectory).relativeFilePath(QDir(root).absoluteFilePath(path));
    const auto ids = resolveTestList({{}, {}, {file + projectId.mid(path.size())}}, console.results_);
    return ids.value(0);
}

QList<ReplyReport> TestsPanel::replyReports(const QString& projectId) const {
    QList<ReplyReport> reports;
    for (int i = 0; i < tabs_->count(); ++i) {
        const auto* console = static_cast<TestConsole*>(tabs_->widget(i));
        const int session = console->session_;
        if (handoffSource(session) != console) {
            continue;
        }
        const auto id = reportNode(*console, projectId);
        if (id.isEmpty()) {
            continue;
        }
        const auto batch = observeTargets({id}, console->results_, session, console->began_);
        const auto state = batch.targets.value(id).state;
        using State = TargetObservation::State;
        QString tree;
        for (const auto& group : handoffs_) {
            if (group.console == console && group.rerun == session && group.selected.contains(id)) {
                tree = group.evidence.value(id).current.tree;
                break;
            }
        }
        const auto outcome = state == State::Passed ? QStringLiteral("passed")
                           : state == State::Failed ? QStringLiteral("failed")
                           : state == State::Skipped ? QStringLiteral("skipped") : QStringLiteral("error");
        reports.append({session, console->windowTitle(), outcome, tree});
    }
    return reports;
}

// 負編號讓選案與正式交辦分開。共用執行器，但選案不覆寫原驗收結果。
// Negative IDs keep planning runs on the same runner without replacing receipt evidence.
int TestsPanel::planGroup(TestConsole* console, const QString& id) {
    int number = 0;
    for (auto it = handoffs_.cbegin(); it != handoffs_.cend() && it.key() < 0; ++it) {
        if (it->console == console && it->plannerConfiguration == console->configuration_) {
            number = it.key();
            break;
        }
    }
    if (!number) {
        number = --nextIntegration_;
        auto& group = handoffs_[number];
        group.console = console;
        group.plannerConfiguration = console->configuration_;
        group.baseline = console->lastConfigurationRun_;
        group.command = console->command_;
    }
    auto& group = handoffs_[number];
    if (!group.ids.contains(id)) {
        group.ids.append(id);
        const auto batch = observeTargets({id}, console->results_, console->session_, console->began_);
        auto observation = batch.targets.value(id);
        observation.conditions = console->conditions_.value(id);
        group.evidence[id].record(observation, true);
    }
    return number;
}

bool TestsPanel::noteReplyTest(int session, const QString& projectId) {
    auto* console = handoffSource(session);
    const auto id = console ? reportNode(*console, projectId) : QString();
    if (id.isEmpty()) {
        return false;
    }
    const int group = planGroup(console, id);
    handoffs_[group].external[id] = {tr("External claim only")};
    emit handoffChanged(group);
    return true;
}

int TestsPanel::rerunReply(int session, const QString& projectId) {
    auto* console = handoffSource(session);
    const auto id = console ? reportNode(*console, projectId) : QString();
    if (id.isEmpty()) {
        return 0;
    }
    const int number = planGroup(console, id);
    handoffs_[number].external[id] = {tr("External claim only")};
    runTargets({id}, false, number);
    return handoffs_.value(number).rerun;
}

bool TestsPanel::setTestEnvironment(int number, const QString& id, int session, bool required) {
    auto* console = handoffSource(session);
    const auto local = console ? reportNode(*console, projectNode(number, id)) : QString();
    if (local.isEmpty() || handoffs_.value(number).console == console) {
        return false;
    }
    const int key = planGroup(console, local);
    auto& group = handoffs_[number];
    auto& entries = group.environments[id];
    bool changed = required;
    for (const auto& entry : entries) {
        if (entry.group == key && entry.required == required) {
            return true;
        }
        if (entry.title == console->windowTitle()) {
            changed |= entry.required;
        }
    }
    entries.removeIf([console](const Environment& item) { return item.title == console->windowTitle(); });
    entries.append({key, console->windowTitle(), local, required, handoffs_.value(key).rerun});
    if (changed) {
        ++group.revision;
    }
    emit handoffChanged(number);
    return true;
}

QStringList TestsPanel::environmentGaps(int number, const QString& id, const QString& tree) const {
    QStringList gaps;
    const auto checks = handoffs_.value(number).environments.value(id);
    for (const auto& entry : checks) {
        if (!entry.required) {
            continue;
        }
        const auto group = handoffs_.value(entry.group);
        const auto observed = group.evidence.value(entry.node).current;
        if (!environmentPassed(entry, tree)) {
            gaps << QStringList{entry.title, entry.node, describe(observed), tr("Local rerun required")}.join(QStringLiteral(" · "));
        }
    }
    return gaps;
}

bool TestsPanel::environmentPassed(const Environment& entry, const QString& tree) const {
    if (!runPassed(entry.group, entry.node, tree)) {
        return false;
    }
    const auto group = handoffs_.value(entry.group);
    const auto observed = group.evidence.value(entry.node).current;
    return group.rerun != entry.assignedAfter && !group.console->isRunning() && !observed.conditions.configDigest.isEmpty()
        && observed.conditions.configDigest == group.console->conditions_.value(entry.node).configDigest;
}

}  // namespace je
