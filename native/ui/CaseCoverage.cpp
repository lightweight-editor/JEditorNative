#include "ui/TestsPanel.h"

#include "core/LspTypes.h"
#include "core/Review.h"
#include "core/RunAnything.h"
#include "ui/CoveragePanel.h"
#include "ui/RunPanel.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {
namespace {
constexpr int kWidth = 960;
constexpr int kHeight = 540;
constexpr int kMaxChanges = 10000;

QString markLabel(CoverageMark mark) {
    switch (mark) {
    case CoverageMark::Covered: return TestsPanel::tr("Executed");
    case CoverageMark::Missing: return TestsPanel::tr("Not executed");
    case CoverageMark::Partial: return TestsPanel::tr("Partial branch");
    case CoverageMark::None: return TestsPanel::tr("No data");
    }
    return {};
}

using Reports = QMap<QString, const CoverageSnapshot*>;

void addLine(QTreeWidget* table, const Reports& reports, const QString& id, const QString& path, int line) {
    QStringList hit;
    QStringList missing;
    QStringList unknown;
    CoverageMark selected = CoverageMark::None;
    const auto key = pathKey(path);
    for (auto it = reports.cbegin(); it != reports.cend(); ++it) {
        const auto mark = it.value() ? it.value()->marks.value(key).value(line) : CoverageMark::None;
        if (mark == CoverageMark::None) {
            unknown.append(it.key());
        } else if (mark == CoverageMark::Missing) {
            missing.append(it.key());
        } else {
            hit.append(it.key());
        }
        if (it.key() == id) {
            selected = mark;
        }
    }
    auto* row = new QTreeWidgetItem(table, {path + u':' + QString::number(line + 1), markLabel(selected),
                                            hit.join(u'\n'), missing.join(u'\n'), unknown.join(u'\n')});
    row->setData(0, Qt::UserRole, path);
    row->setData(1, Qt::UserRole, line);
    row->setData(2, Qt::UserRole, (!hit.isEmpty() || !missing.isEmpty()) && path.endsWith(QStringLiteral(".py")));
}

}  // namespace

void TestsPanel::setCaseCoverage(CoveragePanel* panel, RunPanel* runs, std::function<const Review*()> review,
                                 std::function<QString(const QString&)> reviewPath) {
    coverage_ = panel;
    runs_ = runs;
    review_ = std::move(review);
    reviewPath_ = std::move(reviewPath);
    connect(panel, &CoveragePanel::reportReady, this, [this] {
        for (auto it = handoffs_.begin(); it != handoffs_.end(); ++it) {
            const auto pending = it->pending;
            for (const auto& request : pending) {
                if (!coverage_ || !coverage_->caseReport(request)) {
                    continue;
                }
                sample(this, [this, request, number = it.key()](const QString& tree) {
                    auto group = handoffs_.find(number);
                    if (group == handoffs_.end() || group->pending.value(request.node) != request) {
                        return;
                    }
                    group->pending.remove(request.node);
                    if (tree == request.tree && (!unsaved_ || !unsaved_()) && group->console
                        && sameLocalCommand(group->command, group->console->command_)) {
                        group->measurements.insert(request.node, request);
                    }
                    emit handoffChanged(number);
                });
            }
        }
    });
}

QString TestsPanel::coveredChange(const Handoff& group, const QString& id) const {
    const auto* review = review_ ? review_() : nullptr;
    const auto measurement = group.measurements.value(id);
    const auto* report = coverage_ && measurement.run ? coverage_->caseReport(measurement) : nullptr;
    if (!review || !report) {
        return {};
    }
    for (const auto& file : review->files) {
        const auto path = reviewPath_ ? reviewPath_(file.change.path) : QDir(integrationRoot(group.command)).filePath(file.change.path);
        const auto marks = report->marks.value(pathKey(path));
        for (const auto& hunk : file.hunks) {
            const auto first = hunk.range.currentStart;
            for (int line = first; line < first + hunk.range.currentCount && line < marks.size(); ++line) {
                if (marks.value(line) == CoverageMark::Covered || marks.value(line) == CoverageMark::Partial) {
                    return tr("Executed") + QStringLiteral(" · %1:%2 · %3").arg(file.change.path).arg(line + 1).arg(measurement.tree);
                }
            }
        }
    }
    return {};
}

bool TestsPanel::hasCoverage(const Handoff& handoff, const QString& id, const QString& tree) const {
    const auto source = handoff.measurements.value(id);
    const auto current = handoff.evidence.value(id).current;
    return coverage_ && handoff.console && sameLocalCommand(handoff.command, handoff.console->command_)
           && source.node == id && source.tree == tree && source.config == current.conditions.configDigest
           && coverage_->caseReport(source);
}

void TestsPanel::measureCase(int number, const QString& id) {
    auto it = handoffs_.find(number);
    if (!coverage_ || !runs_ || it == handoffs_.end() || !it->console || !it->ids.contains(id) || !validTestNode(id)
        || it->console->isRunning() || !sameLocalCommand(it->command, it->console->command_)) {
        return;
    }
    const auto version = it->evidence.value(id).current.conditions.configDigest;
    if (version.isEmpty() || (unsaved_ && unsaved_())) {
        emit coverage_->reportFailed(tr("Save changes and rerun the local case first"));
        return;
    }
    const int run = ++nextMeasurement_;
    it->measurements.remove(id);
    it->pending[id] = {run, id, {}, version};
    sample(this, [this, number, id, run](const QString& tree) {
        auto group = handoffs_.find(number);
        if (group == handoffs_.end() || group->pending.value(id).run != run || !group->console || !coverage_ || !runs_
            || !group->ids.contains(id) || !sameLocalCommand(group->command, group->console->command_)) {
            return;
        }
        if (tree.isEmpty() || (unsaved_ && unsaved_())) {
            emit coverage_->reportFailed(tr("Unable to verify saved files"));
            return;
        }
        group->pending[id].tree = tree;
        RunConfig config;
        config.kind = RunConfig::Kind::Pytest;
        config.name = group->console->windowTitle() + QStringLiteral(" · ") + id;
        config.interpreterOptions = joinCommandLine(group->command.arguments.mid(0, group->command.arguments.indexOf(QStringLiteral("-m"))));
        const auto again = [self = QPointer(this), number, id, boundary = projectBoundary_] {
            if (self && self->projectBoundary_ == boundary) {
                self->measureCase(number, id);
            }
        };
        coverage_->run(runs_, config, group->command, integrationRoot(group->command), again, group->pending.value(id));
    });
    emit handoffChanged(number);
}

void TestsPanel::showCaseLines(int number, const QString& id) {
    if (!caseDialog_ || !handoffTargets(number).contains(id)) {
        return;
    }
    auto* view = new QDialog(caseDialog_);
    view->setAttribute(Qt::WA_DeleteOnClose);
    view->setWindowTitle(tr("Changed lines"));
    view->resize(scaled(kWidth), scaled(kHeight));
    auto* layout = new QVBoxLayout(view);
    auto* status = new QLabel(view);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto* table = new QTreeWidget(view);
    table->setHeaderLabels({tr("Location"), id, tr("Executed"), tr("Not executed"), tr("No data")});
    table->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    layout->addWidget(table);
    auto* cases = new QComboBox(view);
    cases->addItems(handoffTargets(number));
    cases->setCurrentText(id);
    layout->addWidget(cases);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, view);
    auto* debug = buttons->addButton(tr("Debug at line"), QDialogButtonBox::ActionRole);
    debug->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, view, &QDialog::close);
    connect(table, &QTreeWidget::currentItemChanged, view, [debug](QTreeWidgetItem* row) {
        debug->setEnabled(row && row->data(2, Qt::UserRole).toBool());
    });
    connect(table, &QTreeWidget::itemActivated, view, [this](QTreeWidgetItem* row) {
        emit locationActivated(row->data(0, Qt::UserRole).toString(), row->data(1, Qt::UserRole).toInt(), 0);
    });
    connect(debug, &QPushButton::clicked, view, [=, this] {
        auto* row = table->currentItem();
        if (!row || !row->data(2, Qt::UserRole).toBool()) {
            return;
        }
        const auto path = row->data(0, Qt::UserRole).toString();
        const int line = row->data(1, Qt::UserRole).toInt();
        const auto node = cases->currentText();
        auto* confirm = new QMessageBox(QMessageBox::Question, tr("Debug at line"),
            tr("Set a breakpoint at %1:%2 and debug %3?").arg(path).arg(line + 1).arg(node),
            QMessageBox::Yes | QMessageBox::Cancel, view);
        confirm->setTextFormat(Qt::PlainText);
        confirm->setAttribute(Qt::WA_DeleteOnClose);
        confirm->setDefaultButton(QMessageBox::Cancel);
        connect(confirm, &QMessageBox::finished, view, [=, this](int answer) {
            if (answer != QMessageBox::Yes) {
                return;
            }
            sample(view, [=, this](const QString& tree) {
                const auto group = handoffs_.value(number);
                if (!group.console || tree.isEmpty() || view->property("tree").toString() != tree || (unsaved_ && unsaved_())
                    || !group.ids.contains(node) || !validTestNode(node) || !sameLocalCommand(group.command, group.console->command_)) {
                    status->setText(tr("Files changed · rerun to verify"));
                    return;
                }
                auto command = group.command;
                command.arguments = singleTestArguments(command.arguments, QDir(command.workingDirectory).absoluteFilePath(node));
                emit debugLineRequested(command, path, line);
            });
        });
        confirm->open();
    });
    sample(view, [this, view, number, id](const QString& tree) { fillCaseLines(view, number, id, tree); });
    view->show();
}

void TestsPanel::fillCaseLines(QDialog* view, int number, const QString& id, const QString& tree) {
    auto* status = view->findChild<QLabel*>();
    const auto group = handoffs_.value(number);
    const auto* review = review_ ? review_() : nullptr;
    if (!review || !group.console || review->to != tree || tree.isEmpty() || (unsaved_ && unsaved_())) {
        status->setText(tr("Open Review Changes for this version first"));
        return;
    }
    Reports reports;
    for (const auto& target : group.ids) {
        reports[target] = hasCoverage(group, target, tree) ? coverage_->caseReport(group.measurements.value(target)) : nullptr;
    }
    if (!reports.value(id)) {
        status->setText(tr("Case coverage required"));
        return;
    }
    view->setProperty("tree", tree);
    status->setText(group.console->windowTitle() + QStringLiteral(" · ") + tree);
    auto* table = view->findChild<QTreeWidget*>();
    for (const auto& file : review->files) {
        const auto path = reviewPath_ ? reviewPath_(file.change.path) : QDir(integrationRoot(group.command)).filePath(file.change.path);
        for (const auto& hunk : file.hunks) {
            const auto& range = hunk.range;
            for (int i = 0; i < range.currentCount; ++i) {
                if (table->topLevelItemCount() >= kMaxChanges) {
                    status->setText(tr("Some changes are hidden"));
                    return;
                }
                addLine(table, reports, id, path, range.currentStart + i);
            }
        }
    }
}

}  // namespace je
