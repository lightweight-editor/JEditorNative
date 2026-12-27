#include "ui/SequenceRuns.h"

#include "ui/CaseSequenceDialog.h"
#include "ui/SharedDebug.h"
#include "ui/TestsPanel.h"

#include <QDir>
#include <QFutureWatcher>
#include <QTabWidget>
#include <QPlainTextEdit>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kMaxTrials = 20;
constexpr int kMaxPinned = 2;

bool localPytest(const RunCommand& command) {
    const auto index = command.arguments.indexOf(QStringLiteral("-m"));
    return !command.remote && command.nativeArguments.isEmpty() && index >= 0
           && command.arguments.value(index + 1) == QStringLiteral("pytest");
}

}  // namespace

QString SequenceSample::projectNode(const QString& node) const {
    if (directory.isEmpty() || root.isEmpty() || !validTestNode(node)) return {};
    const auto file = node.section("::", 0, 0);
    const auto local = QDir(root).relativeFilePath(QDir(directory).absoluteFilePath(file)) + node.mid(file.size());
    return shareableNode(local) ? local : QString();
}

SequencePlan SequenceSample::projectOrder() const {
    auto result = trial.plan;
    for (auto& node : result.nodes) node = projectNode(node);
    return result;
}

QMap<QString, QString> SequenceSample::nodeMap() const {
    QMap<QString, QString> nodes;
    for (const auto& step : trial.sequence.steps) {
        if (step.reportIndex < 0) continue;
        const auto project = projectNode(step.node);
        if (!project.isEmpty()) nodes.insert(project, step.node);
    }
    return nodes;
}

QString SequenceRuns::project() const {
    if (panel_->root_) return panel_->root_();
    for (const auto& sample : reports()) {
        if (!sample.root.isEmpty()) return sample.root;
    }
    return {};
}

SequenceRuns::SequenceRuns(TestsPanel* panel) : QObject(panel), panel_(panel) {}

bool SequenceRuns::supports(const TestConsole* console) {
    return console && console->currentProject_ && !console->isRunning() && localPytest(console->command_);
}

void SequenceRuns::open(TestConsole* console, int reportIndex) {
    if (!supports(console)) return;
    if (dialog_) dialog_->close();
    dialog_ = new CaseSequenceDialog(panel_, this, read(console), reportIndex);
    dialog_->show();
}

bool SequenceRuns::openTrial(int session) {
    const auto saved = sample(session);
    if (!available(saved)) return false;
    open(saved.console, -1);
    if (!dialog_) return false;
    dialog_->useTrial(saved);
    return true;
}

void SequenceRuns::reset() {
    emit projectReset();
    if (dialog_) dialog_->close();
    dialog_.clear();
    auto running = active_;
    active_ = {};
    history_.clear();
    if (running.console && running.console->session_ == running.trial.session) running.console->stop();
}

void SequenceRuns::closed(TestConsole* console) {
    if (active_.console == console) active_ = {};
    for (auto& item : history_) {
        if (item.console == console) item.console.clear();
    }
    if (dialog_ && dialog_->sourceConsole() == console) dialog_->close();
    emit changed();
}

bool SequenceRuns::available(const SequenceSample& sample) const {
    const auto console = sample.console;
    return supports(console) && console->configuration_ == sample.configuration && panel_->tabs_->indexOf(console) >= 0;
}

bool SequenceRuns::current(int session, const QString& tree) const {
    const auto entry = sample(session);
    return available(entry) && !tree.isEmpty() && entry.trial.tree == tree && !(panel_->unsaved_ && panel_->unsaved_());
}

SequenceSample SequenceRuns::sample(int session) const {
    for (const auto& item : history_) {
        if (item.trial.session == session) return item;
    }
    return {};
}

SequenceSample SequenceRuns::read(TestConsole* console) const {
    auto item = sample(console->session_);
    if (item.console) return item;
    item.console = console;
    item.configuration = console->configuration_;
    item.title = console->windowTitle();
    item.root = panel_->integrationRoot(console->command_);
    item.directory = console->command_.workingDirectory;
    auto& trial = item.trial;
    trial.session = console->session_;
    trial.sequence = console->sequence_;
    trial.began = console->began_;
    trial.cancelled = console->stopped_;
    trial.processComplete = panel_->handoffSource(console->session_) == console;
    trial.evidence = sequenceEvidence(trial.sequence, console->results_, console->conditions_);
    return item;
}

QList<SequenceSample> SequenceRuns::reports() const {
    QList<SequenceSample> list;
    for (int i = 0; i < panel_->tabs_->count(); ++i) {
        auto* console = static_cast<TestConsole*>(panel_->tabs_->widget(i));
        if (panel_->handoffSource(console->session_) == console) list.append(read(console));
    }
    return list;
}

bool SequenceSample::contains(const SequencePlan& plan) const {
    if (!plan.valid()) return false;
    auto known = selected;
    for (const auto& step : trial.sequence.steps) {
        if (step.reportIndex >= 0) known.insert(step.node);
    }
    return std::all_of(plan.nodes.cbegin(), plan.nodes.cend(), [&](const QString& id) { return known.contains(id); });
}

bool SequenceRuns::run(const SequenceSample& source, const SequencePlan& plan, const SequenceLink& link) {
    return begin(source, plan, link, Purpose::Trial);
}

bool SequenceRuns::runFull(const SequenceSample& source) {
    return begin(source, source.trial.plan, source.link, Purpose::FullConfiguration);
}

bool SequenceRuns::begin(SequenceSample source, SequencePlan plan, SequenceLink link, Purpose purpose) {
    if (busy() || !available(source) || !source.contains(plan) || (panel_->unsaved_ && panel_->unsaved_())) return false;
    const auto console = source.console;
    panel_->tabs_->setCurrentWidget(console);
    if (busy() || !available(source)) return false;
    console->beginRun(purpose == Purpose::Trial, 0, TestConsole::Phase::Sampling);
    if (!console || !console->currentProject_ || console->phase_ != TestConsole::Phase::Sampling) return false;
    purpose_ = purpose;
    active_.console = console;
    active_.title = source.title;
    active_.configuration = source.configuration;
    auto& trial = active_.trial;
    trial.session = console->session_;
    trial.began = console->began_;
    trial.plan = plan;
    active_.directory = source.directory;
    active_.root = source.root;
    if (link.present() && link.local.nodes.value(link.local.target) == plan.nodes.at(plan.target)) active_.link = link;
    active_.selected = QSet<QString>(plan.nodes.cbegin(), plan.nodes.cend());
    trial.origin = active_.link.label();
    trial.variant = active_.link.variant(plan);
    emit started();
    panel_->sample(this, [this, id = trial.session](const QString& tree) {
        if (active_.trial.session == id) verify(tree);
    });
    return true;
}

void SequenceRuns::verify(const QString& tree) {
    const auto console = active_.console;
    if (!console || console->phase_ != TestConsole::Phase::Sampling || active_.trial.session != console->session_) return;
    active_.trial.tree = tree;
    const auto& command = console->command_;
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, console, watcher, id = active_.trial.session] {
        watcher->deleteLater();
        if (!console || active_.trial.session != id || console->session_ != id || console->phase_ != TestConsole::Phase::Sampling) return;
        if (!watcher->result() || (panel_->unsaved_ && panel_->unsaved_())) {
            console->finish(tr("Invalid integration test list"));
            return;
        }
        console->prepare(purpose_ == Purpose::Trial ? active_.trial.plan.nodes : QStringList{});
    });
    watcher->setFuture(QtConcurrent::run(testFilesInside, panel_->integrationRoot(command), command.workingDirectory,
                                         active_.trial.plan.nodes));
}

void SequenceRuns::ended(TestConsole* console) {
    if (active_.console != console || active_.trial.session != console->session_) {
        emit changed();
        return;
    }
    const auto report = read(console);
    auto& trial = active_.trial;
    trial.sequence = report.trial.sequence;
    trial.cancelled = report.trial.cancelled;
    trial.processComplete = report.trial.processComplete;
    trial.evidence = report.trial.evidence;
    if (!trial.processComplete || trial.cancelled) return finish({});
    panel_->sample(this, [this, id = trial.session](const QString& tree) {
        if (active_.trial.session == id) finish(tree);
    });
}

void SequenceRuns::finish(const QString& tree) {
    auto finished = std::exchange(active_, SequenceSample{});
    auto& trial = finished.trial;
    if (!finished.console || finished.console->session_ != trial.session || !available(finished)) {
        emit changed();
        return;
    }
    if (tree != trial.tree || (panel_->unsaved_ && panel_->unsaved_())) trial.tree.clear();
    if (purpose_ == Purpose::FullConfiguration) {
        recordFull(finished);
        emit changed();
        return;
    }
    rememberCounterexamples(finished);
    int lost = 0;
    if (history_.size() >= kMaxTrials) {
        for (auto i = history_.size(); i > 0; --i) {
            if (!history_.at(i - 1).pinned) {
                lost = history_.takeAt(i - 1).trial.session;
                break;
            }
        }
    }
    history_.prepend(finished);
    if (lost) emit invalidated(lost);
    emit settled(trial.session);
    emit changed();
}

bool SequenceRuns::pin(int session) {
    const auto pins = std::count_if(history_.cbegin(), history_.cend(), [](const auto& item) { return item.pinned; });
    for (auto& entry : history_) {
        if (entry.trial.session == session) {
            if (!entry.pinned && pins >= kMaxPinned) return false;
            entry.pinned = !entry.pinned;
            emit changed();
            return true;
        }
    }
    return false;
}

void SequenceRuns::remove(int session) {
    if (history_.removeIf([session](const auto& item) { return !session || item.trial.session == session; })) {
        emit invalidated(session);
        emit changed();
    }
}

void SequenceRuns::stop() {
    if (!active_.console || active_.console->session_ != active_.trial.session) return;
    if (active_.console->isRunning()) return active_.console->stop();
    active_.trial.cancelled = true;
    finish({});
}

void SequenceRuns::locate(const SequenceSample& sample, const QString& path, int line) {
    if (!available(sample) || path.isEmpty()) return;
    const auto& command = sample.console->command_;
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [=, this] {
        watcher->deleteLater();
        if (watcher->result() && available(sample)) {
            emit panel_->locationActivated(sample.console->absolutePath(path), qMax(0, line), 0);
        }
    });
    watcher->setFuture(QtConcurrent::run(testFilesInside, panel_->integrationRoot(command), command.workingDirectory,
                                         QStringList{path + QStringLiteral("::location")}));
}

void SequenceRuns::showResult(const SequenceSample& sample, int row) {
    const auto console = sample.console;
    if (!available(sample) || row < 0 || console->session_ != sample.trial.session || row >= console->results_.size()) return;
    panel_->tabs_->setCurrentWidget(console);
    const auto& test = console->results_.at(row);
    auto* details = new QDialog(panel_);
    details->setAttribute(Qt::WA_DeleteOnClose);
    details->setWindowTitle(test.nodeId);
    details->resize(720, 420);
    auto* text = new QPlainTextEdit;
    text->setReadOnly(true);
    text->setPlainText(test.message + u'\n' + test.details);
    (new QVBoxLayout(details))->addWidget(text);
    connect(panel_, &TestsPanel::runningChanged, details, &QDialog::reject);
    details->show();
}

QString SequenceRuns::options(const SequenceSample& source) const {
    if (!available(source)) return {};
    const auto& args = source.console->command_.arguments;
    const auto prefix = pytestPrefix(args);
    const auto kept = pytestSelectionOptions(args, prefix.size());
    QStringList flags;
    for (int i = 0; i < kept.size(); ++i) {
        const auto& flag = kept.at(i);
        flags << flag.section(u'=', 0, 0);
        if (!flag.contains(u'=')) ++i;
    }
    const QString names = flags.isEmpty() ? tr("None") : flags.join(u' ');
    return tr("Retained options: %1. Other arguments are replaced by the selected steps.").arg(names);
}

QString SequenceRuns::summary(const SequenceSample& source, bool includeNodes, bool observed, const QString& expected,
                              bool includeOrder, bool includeTarget) const {
    const auto& trial = source.trial;
    QHash<QString, int> numbers;
    const auto names = [&](const QStringList& nodes) {
        QStringList labels;
        for (const auto& id : nodes) {
            if (!numbers.contains(id)) numbers.insert(id, static_cast<int>(numbers.size()) + 1);
            labels << (includeNodes ? id : QStringLiteral("T%1").arg(numbers.value(id)));
        }
        return labels.join(QStringLiteral(" → "));
    };
    QStringList lines;
    if (includeOrder) lines << tr("Requested") << names(trial.plan.nodes);
    if (includeTarget) lines << tr("Target step %1").arg(trial.plan.target + 1);
    if (observed) lines << tr("Observed") << names(trial.sequence.actual()) << trialStatusText(trial.status());
    if (!expected.trimmed().isEmpty()) lines << tr("Expected") << expected.trimmed();
    return lines.join(u'\n');
}

QStringList SequenceRuns::references(int session) const {
    return referencedBy ? referencedBy(session) : QStringList{};
}

}  // namespace je
