#include "ui/TestsPanel.h"

#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {
namespace {
using State = TargetObservation::State;
using Key = QPair<int, QString>;
constexpr int kWidth = 980;
constexpr int kHeight = 560;
constexpr int kCandidateLimit = 1000;

struct Cell {
    QString title;
    QString projectId;
    QStringList reasons;
    QStringList blockers;
};

QString keyLabel(int number) {
    return QStringLiteral("#%1").arg(number);
}

}  // namespace

class RerunDialog final : public QDialog {
public:
    RerunDialog(TestsPanel* panel, QList<int> numbers, QHash<int, QStringList> reasons)
        : QDialog(panel), panel_(panel), numbers_(std::move(numbers)), reasons_(std::move(reasons)) {
        setWindowTitle(TestsPanel::tr("Plan reruns"));
        setAttribute(Qt::WA_DeleteOnClose);
        resize(scaled(kWidth), scaled(kHeight));
        auto* layout = new QVBoxLayout(this);
        auto* note = new QLabel(TestsPanel::tr("Run one configuration at a time. Verify the full original target separately."), this);
        note->setWordWrap(true);
        layout->addWidget(note);
        differences_ = new QCheckBox(TestsPanel::tr("Show conflicting outcomes only"), this);
        layout->addWidget(differences_);
        list_ = new QTreeWidget(this);
        list_->setObjectName("rerunPlan");
        list_->setHeaderLabels({TestsPanel::tr("Node ID"), TestsPanel::tr("Configuration"), TestsPanel::tr("Result"),
            TestsPanel::tr("Required by"), TestsPanel::tr("Sources"), QStringLiteral("Python"), TestsPanel::tr("Interpreter"),
            TestsPanel::tr("Configuration fingerprint"), TestsPanel::tr("Version")});
        list_->header()->setStretchLastSection(false);
        list_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        layout->addWidget(list_);
        controls(layout);
        connect(differences_, &QCheckBox::toggled, this, [this] { render(); });
        connect(panel_, &TestsPanel::handoffChanged, this, [this] { refresh(); }, Qt::QueuedConnection);
        connect(panel_, &TestsPanel::runningChanged, this, [this] { refresh(); }, Qt::QueuedConnection);
        connect(list_, &QTreeWidget::currentItemChanged, this, [this] { updateButtons(); });
        sample();
    }

private:
    void sample() {
        refresh();
        panel_->sample(this, [this](const QString& tree) {
            tree_ = tree;
            refresh();
        });
    }

    template<class Action>
    QPushButton* button(QHBoxLayout* row, const QString& label, Action action) {
        auto* item = new QPushButton(label, this);
        item->setAutoDefault(false);
        row->addWidget(item);
        connect(item, &QPushButton::clicked, this, action);
        return item;
    }

    void controls(QVBoxLayout* layout) {
        auto* run = new QHBoxLayout;
        layout->addLayout(run);
        button(run, TestsPanel::tr("Next unverified"), [this] { next(); });
        run_ = button(run, TestsPanel::tr("Run group"), [this] { runGroup(); });
        run_->setObjectName("runGroup");
        report_ = button(run, TestsPanel::tr("Show report"), [this] { showReport(); });
        debug_ = button(run, TestsPanel::tr("Debug failure"), [this] {
            const auto key = current();
            panel_->previewDebug(this, key.first, key.second);
        });
        button(run, TestsPanel::tr("Refresh"), [this] { sample(); });
        target_ = new QComboBox(this);
        target_->setObjectName("planTarget");
        layout->addWidget(target_);
        environments_ = new QComboBox(this);
        environments_->setObjectName("planEnvironment");
        layout->addWidget(environments_);
        for (auto* box : {target_, environments_}) {
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        }
        connect(target_, &QComboBox::currentIndexChanged, this, [this] { choices(); });
        auto* edits = new QHBoxLayout;
        layout->addLayout(edits);
        required_ = new QCheckBox(TestsPanel::tr("Required"), this);
        edits->addWidget(required_);
        button(edits, TestsPanel::tr("Apply environment"), [this] { apply(); });
        button(edits, TestsPanel::tr("Remove environment"), [this] { remove(); });
        button(edits, TestsPanel::tr("Verify original"), [this] {
            const int number = target_->currentData().toInt();
            if (panel_->handoffs_.contains(number)) {
                panel_->runTargets(panel_->handoffTargets(number), false, number);
            }
        });
    }

    void choices() {
        const auto saved = environments_->currentText();
        environments_->clear();
        const int number = target_->currentData().toInt();
        const auto id = target_->currentData(Qt::UserRole + 1).toString();
        const auto group = panel_->handoffs_.value(number);
        const bool valid = group.console && sameLocalCommand(group.command, group.console->command_);
        const auto directory = group.console ? group.command.workingDirectory : group.originalDirectory;
        const auto projectId = valid ? panel_->projectNode(number, id) : QString();
        required_->setEnabled(!projectId.isEmpty());
        for (int i = 0; i < panel_->tabs_->count(); ++i) {
            const auto* console = static_cast<TestConsole*>(panel_->tabs_->widget(i));
            if (panel_->handoffSource(console->session_) != console || (valid && console == group.console)) {
                continue;
            }
            if (!valid && !directory.isEmpty() && directory != console->command_.workingDirectory) {
                continue;
            }
            for (const auto& test : console->results_) {
                if (!validTestNode(test.nodeId)) {
                    continue;
                }
                const auto file = QDir(console->command_.workingDirectory).absoluteFilePath(test.file);
                const auto node = QDir(panel_->integrationRoot(console->command_)).relativeFilePath(file)
                                + test.nodeId.mid(test.file.size());
                if (id.isEmpty() || (projectId.isEmpty() ? id == test.nodeId : projectId == node)) {
                    const auto label = QStringList{console->windowTitle(), console->command_.program, node}.join(QStringLiteral(" · "));
                    environments_->addItem(label, console->session_);
                    environments_->setItemData(environments_->count() - 1, node, Qt::UserRole + 1);
                }
                if (environments_->count() >= kCandidateLimit) {
                    break;
                }
            }
        }
        environments_->setCurrentIndex(environments_->findText(saved));
        environments_->setPlaceholderText(TestsPanel::tr("Choose a local report and interpreter"));
    }

    void apply() {
        const int number = target_->currentData().toInt();
        const auto id = target_->currentData(Qt::UserRole + 1).toString();
        const int session = environments_->currentData().toInt();
        auto* console = panel_->handoffSource(session);
        if (!console || !number) {
            return;
        }
        if (id.isEmpty()) {
            const auto local = panel_->reportNode(*console, environments_->currentData(Qt::UserRole + 1).toString());
            if (!local.isEmpty()) {
                manual_.insert({panel_->planGroup(console, local), local}, keyLabel(number));
            }
        } else if (!required_->isEnabled() && panel_->handoffs_.contains(number)) {
            auto& group = panel_->handoffs_[number];
            const auto directory = group.console ? group.command.workingDirectory : group.originalDirectory;
            const bool changed = !group.console || !sameLocalCommand(group.command, group.console->command_);
            if (changed && (directory.isEmpty() || directory == console->command_.workingDirectory)
                && resolveTestList({{}, {}, group.ids}, console->results_).size() == group.ids.size()) {
                group.console = console;
                group.command = console->command_;
                group.baseline = console->lastConfigurationRun_;
                group.complete = false;
                group.result.clear();
                group.evidence.clear();
                group.comparisons.clear();
                group.measurements.clear();
                group.pending.clear();
                group.failures.clear();
                group.unexpected.clear();
                group.rerun = 0;
                ++group.revision;
                panel_->refreshHandoff();
                emit panel_->handoffChanged(number);
            }
        } else {
            panel_->setTestEnvironment(number, id, session, required_->isChecked());
        }
        refresh();
    }

    void remove() {
        const int number = target_->currentData().toInt();
        const auto id = target_->currentData(Qt::UserRole + 1).toString();
        auto group = panel_->handoffs_.find(number);
        const auto key = current();
        if (group == panel_->handoffs_.end() || !group->environments.contains(id)) {
            manual_.remove(key);
            refresh();
            return;
        }
        auto& entries = group->environments[id];
        if (entries.removeIf([&](const TestsPanel::Environment& e) { return e.group == key.first && e.node == key.second; })) {
            ++group->revision;
            emit panel_->handoffChanged(number);
            refresh();
        }
    }

    void addTarget(int number, const QString& id) {
        const auto group = panel_->handoffs_.value(number);
        const auto source = keyLabel(number);
        auto reasons = reasons_.value(number);
        reasons.prepend(source);
        target_->addItem(reasons.join(QStringLiteral(" · ")) + u' ' + id, number);
        target_->setItemData(target_->count() - 1, id, Qt::UserRole + 1);
        const auto projectId = panel_->projectNode(number, id);
        const bool valid = group.console && sameLocalCommand(group.command, group.console->command_);
        const int key = valid ? panel_->planGroup(group.console, id) : number;
        auto& cell = cells_[{key, id}];
        cell.title = valid ? group.console->windowTitle() : TestsPanel::tr("Configuration changed");
        cell.projectId = projectId;
        cell.reasons.append(reasons);
        if (!panel_->runPassed(number, id, tree_)) {
            cell.blockers << source;
        }
        for (const auto& check : group.environments.value(id)) {
            auto& linked = cells_[{check.group, check.node}];
            linked.title = check.title;
            linked.projectId = projectId;
            linked.reasons << source + u' ' + (check.required ? TestsPanel::tr("Required") : TestsPanel::tr("Optional"));
            if (check.required && !panel_->environmentPassed(check, tree_)) {
                linked.blockers << source;
            }
        }
    }

    void refresh() {
        const auto number = target_->currentData();
        const auto target = target_->currentData(Qt::UserRole + 1);
        QSignalBlocker block(target_);
        target_->clear();
        cells_.clear();
        for (int n : numbers_) {
            const auto ids = panel_->handoffTargets(n);
            if (ids.isEmpty()) {
                auto& empty = cells_[{n, {}}];
                empty.reasons = reasons_.value(n);
                empty.reasons.prepend(keyLabel(n));
                target_->addItem(empty.reasons.join(QStringLiteral(" · ")), n);
            }
            for (const auto& id : ids) {
                addTarget(n, id);
            }
        }
        for (int i = 0; i < target_->count(); ++i) {
            if (target_->itemData(i) == number && target_->itemData(i, Qt::UserRole + 1) == target) {
                target_->setCurrentIndex(i);
            }
        }
        const auto groups = panel_->handoffs_;
        for (const auto& group : groups) {
            if (!group.console || !sameLocalCommand(group.command, group.console->command_)
                || (group.plannerConfiguration && group.plannerConfiguration != group.console->configuration_)) {
                continue;
            }
            for (const auto& id : group.ids) {
                const auto line = panel_->coveredChange(group, id);
                if (line.isEmpty() && !group.external.contains(id)) {
                    continue;
                }
                const auto key = panel_->planGroup(group.console, id);
                auto& cell = cells_[{key, id}];
                if (!line.isEmpty()) {
                    cell.reasons << line;
                }
                if (group.external.contains(id)) {
                    cell.reasons << TestsPanel::tr("External claim only");
                }
            }
        }
        for (auto it = manual_.cbegin(); it != manual_.cend(); ++it) {
            cells_[it.key()].reasons << it.value();
        }
        choices();
        render();
    }

    Key current() const {
        const auto* item = list_->currentItem();
        return item ? Key{item->data(0, Qt::UserRole).toInt(), item->data(1, Qt::UserRole).toString()} : Key{};
    }

    bool available(int group) const {
        const auto it = panel_->handoffs_.constFind(group);
        return it != panel_->handoffs_.cend() && it->console && !it->console->isRunning()
            && it->plannerConfiguration && it->plannerConfiguration == it->console->configuration_;
    }

    void render() {
        const auto focus = current();
        list_->clear();
        QHash<QString, QSet<State>> outcomes;
        for (auto it = cells_.begin(); it != cells_.end(); ++it) {
            const auto& key = it.key();
            if (it->projectId.isEmpty()) {
                it->projectId = panel_->projectNode(key.first, key.second);
            }
            outcomes[it->projectId].insert(panel_->handoffs_.value(key.first).evidence.value(key.second).current.state);
        }
        for (auto it = cells_.begin(); it != cells_.end(); ++it) {
            const auto& key = it.key();
            const auto group = panel_->handoffs_.value(key.first);
            const auto sample = group.evidence.value(key.second).current;
            const auto states = outcomes.value(it->projectId);
            if (differences_->isChecked() && (it->projectId.isEmpty() || states.size() < 2 || !states.contains(State::Passed))) {
                continue;
            }
            QString result = TestsPanel::describe(sample);
            if (group.console && group.console->isRunning()) {
                result = TestsPanel::tr("Running…");
            } else if (!available(key.first)) {
                result = TestsPanel::tr("Configuration changed");
            } else if (!group.rerun || sample.session != group.rerun) {
                result = TestsPanel::tr("Not run") + QStringLiteral(" · ") + result;
            } else if (sample.tree.isEmpty() || sample.tree != tree_ || (panel_->unsaved_ && panel_->unsaved_())) {
                result += QStringLiteral(" · ") + TestsPanel::tr("Local rerun required");
            }
            it->reasons.removeDuplicates();
            const auto title = it->title.isEmpty() && group.console ? group.console->windowTitle() : it->title;
            const auto node = key.second.isEmpty() ? TestsPanel::tr("No local test cases") : key.second;
            auto* row = new QTreeWidgetItem(list_, {node, title, result, it->blockers.join(u' '), it->reasons.join(u'\n'),
                sample.conditions.pythonVersion, group.command.program, sample.conditions.configDigest, sample.tree});
            row->setData(0, Qt::UserRole, key.first);
            row->setData(1, Qt::UserRole, key.second);
            if (focus == key) {
                list_->setCurrentItem(row);
            }
        }
        if (!list_->currentItem()) {
            list_->setCurrentItem(list_->topLevelItem(0));
        }
        updateButtons();
    }

    void updateButtons() {
        const auto key = current();
        const auto group = panel_->handoffs_.value(key.first);
        const auto sample = group.evidence.value(key.second).current;
        const bool ready = available(key.first) && !key.second.isEmpty();
        run_->setEnabled(ready);
        report_->setEnabled(ready && sample.session && group.console->session_ == sample.session);
        debug_->setEnabled(ready && sample.state == State::Failed && sample.session == group.console->session_);
    }

    void next() {
        const int count = list_->topLevelItemCount();
        const int start = list_->indexOfTopLevelItem(list_->currentItem());
        for (int i = 1; i <= count; ++i) {
            auto* row = list_->topLevelItem((start + i) % count);
            if (!row->text(3).isEmpty() && available(row->data(0, Qt::UserRole).toInt())) {
                list_->setCurrentItem(row);
                return;
            }
        }
    }

    void runGroup() {
        const int group = current().first;
        if (!available(group)) {
            return;
        }
        QStringList ids;
        for (auto it = cells_.cbegin(); it != cells_.cend(); ++it) {
            if (it.key().first == group) {
                ids << it.key().second;
            }
        }
        panel_->runTargets(ids, false, group, true);
    }

    void showReport() {
        const auto key = current();
        const auto group = panel_->handoffs_.value(key.first);
        const auto sample = group.evidence.value(key.second).current;
        if (!available(key.first) || group.console->session_ != sample.session) {
            return;
        }
        panel_->tabs_->setCurrentWidget(group.console);
        group.console->filter_->setText(key.second);
        close();
        if (sample.failureLine >= 0 && validTestNode(sample.failurePath + QStringLiteral("::location"))) {
            emit panel_->locationActivated(group.console->absolutePath(sample.failurePath), sample.failureLine, 0);
        }
    }

    TestsPanel* panel_;
    QList<int> numbers_;
    QHash<int, QStringList> reasons_;
    QString tree_;
    QMap<Key, Cell> cells_;
    QMap<Key, QString> manual_;
    QTreeWidget* list_;
    QComboBox* target_;
    QComboBox* environments_;
    QCheckBox* differences_;
    QCheckBox* required_;
    QPushButton* run_;
    QPushButton* report_;
    QPushButton* debug_;
};

void TestsPanel::planReruns(const QList<int>& numbers, const QHash<int, QStringList>& reasons) {
    if (plan_) {
        plan_->close();
    }
    plan_ = new RerunDialog(this, numbers, reasons);
    plan_->show();
}

}  // namespace je
