#include "ui/HandoffImpactView.h"

#include "core/HandoffGaps.h"
#include "core/WorktreeComparison.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTextDocument>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

QString destinationRange(const QString& path, int start, int count) {
    if (start < 0) return path;
    if (count == 1) return path + QStringLiteral(" · ") + QDialog::tr("Line %1").arg(start + 1);
    if (!count) return path + QDialog::tr(" · Before line %1").arg(start + 1);
    return path + QDialog::tr(" · Lines %1–%2").arg(start + 1).arg(start + count);
}

namespace {

QString title(const HandoffItem& item) {
    return item.kind == HandoffItem::Kind::Criterion ? item.body : item.title;
}

QStringList routeNames(const HandoffTeam& team, const QList<QList<int>>& paths) {
    QStringList names;
    for (const auto& path : paths) {
        QStringList steps;
        for (int index : path) {
            steps << team.parts.at(index).name;
        }
        names.append(steps.join(QStringLiteral(" → ")));
    }
    return names;
}

QString ownersOf(const HandoffTeam& team, const ChangeRef& link) {
    QStringList items;
    for (auto it = team.checks.cbegin(); it != team.checks.cend(); ++it) {
        if (it->links.contains(link)) {
            items << title(team.source.items.at(it.key()));
        }
    }
    items.sort();
    return items.isEmpty() ? QDialog::tr("Unassigned") : items.join(u'\n');
}

QString rangeName(const ChangeRef& ref) {
    return destinationRange(ref.path, ref.targetStart, ref.targetCount);
}

QString changeName(const ChangeRef& ref) {
    return rangeName(ref) + QStringLiteral(" · ") + ref.source;
}

QList<ChangeRef> showChanges(QTreeWidget* table, const HandoffTeam& team, int row, const IntegrationReport* report, bool current) {
    table->setObjectName("impactChanges");
    table->setHeaderLabels({QDialog::tr("Changes"), QDialog::tr("Result"), QDialog::tr("Linked items")});
    table->header()->setSectionResizeMode(QHeaderView::Stretch);
    const auto links = team.checks.value(row).links;
    const auto outdated = report ? outdatedLinks(*report, links) : links;
    QList<ChangeRef> refs;
    if (report) {
        for (const auto& item : report->items) {
            const auto link = changeRef(*report, item);
            refs.append(link);
            const auto state = current ? item.statusText() + QStringLiteral(" · ")
                + (item.satisfied() ? QDialog::tr("Confirmed") : QDialog::tr("Check selected changes in Worktrees."))
                : QDialog::tr("Version changed");
            auto* entry = new QTreeWidgetItem(table, {changeName(link), state, ownersOf(team, link)});
            entry->setToolTip(0, Qt::convertFromPlainText(changeName(link)));
            if (outdated.contains(link)) {
                entry->setFlags(entry->flags() & ~Qt::ItemIsUserCheckable);
                entry->setText(1, QDialog::tr("Unknown"));
            } else {
                entry->setCheckState(0, links.contains(link) ? Qt::Checked : Qt::Unchecked);
            }
            entry->setToolTip(1, Qt::convertFromPlainText(entry->text(1) + u'\n' + item.reason));
        }
    }
    for (const auto& link : outdated) {
        refs.append(link);
        auto* entry = new QTreeWidgetItem(table, {changeName(link), QDialog::tr("Version changed"), ownersOf(team, link)});
        entry->setToolTip(0, Qt::convertFromPlainText(changeName(link)));
        entry->setCheckState(0, Qt::Checked);
    }
    return refs;
}

QStringList showPaths(QTreeWidget* list, const HandoffTeam& team, int row) {
    list->setObjectName("impactPaths");
    list->setHeaderLabels({QDialog::tr("Work plan…"), QDialog::tr("Dependency paths"), QDialog::tr("Draft item")});
    list->header()->setSectionResizeMode(QHeaderView::Stretch);
    const auto paths = impactOf(team, row);
    QStringList result;
    for (auto it = paths.cbegin(); it != paths.cend(); ++it) {
        const auto& part = team.parts.at(it.key());
        const auto names = routeNames(team, it.value());
        QStringList items;
        for (int i = 0; i < team.source.items.size(); ++i) {
            if (part.rows.contains(i)) {
                items << title(team.source.items.at(i));
            }
        }
        auto* entry = new QTreeWidgetItem(list, {part.name + QStringLiteral(" · #%1").arg(part.receipt), names.join(u'\n'), items.join(u'\n')});
        entry->setData(0, Qt::UserRole, part.testKey());
        if (part.testKey()) {
            entry->setCheckState(0, Qt::Checked);
        }
        for (const auto& name : names) {
            result << name + QStringLiteral(" · #%1").arg(part.receipt);
        }
    }
    return result;
}

void showFindings(QListWidget* list, const HandoffTeam& team, int row, const Coordination* comparison) {
    list->setObjectName("impactCalls");
    const auto approved = team.findings.value(row);
    QStringList options = approved;
    if (comparison) {
        for (const auto& issue : comparison->issues) {
            const auto text = QStringLiteral("%1:%2 → %3:%4 · %5\n%6 · %7").arg(issue.definitionPath).arg(issue.definitionLine)
                .arg(issue.callPath).arg(issue.callLine).arg(issue.reason, comparison->leftTree, comparison->rightTree);
            if (!options.contains(text)) {
                options.append(text);
            }
        }
    }
    for (const auto& label : options) {
        auto* item = new QListWidgetItem(label, list);
        item->setCheckState(approved.contains(label) ? Qt::Checked : Qt::Unchecked);
    }
}

QStringList delta(const QStringList& before, const QStringList& after) {
    QStringList lines;
    for (const auto& item : before) {
        if (!after.contains(item)) {
            lines << QStringLiteral("− ") + item;
        }
    }
    for (const auto& item : after) {
        if (!before.contains(item)) {
            lines << QStringLiteral("+ ") + item;
        }
    }
    return lines;
}

struct ImpactDialog : QDialog {
    QTabWidget* tabs = new QTabWidget;
    QTreeWidget* changes = new QTreeWidget;
    QPushButton* nextLink = new QPushButton;
    int firstOutdated = 0;
    int nextOutdated = -1;
    QPlainTextEdit* trace = new QPlainTextEdit;
    QPushButton* relink = new QPushButton(tr("Use current range"));
    QMap<int, int> replacements;
    QTreeWidget* paths = new QTreeWidget;
    QListWidget* findings = new QListWidget;
    QCheckBox* pin = new QCheckBox(tr("Remember this forecast"));
    QCheckBox* reopen = new QCheckBox(tr("Reopen this item"));
    QList<ChangeRef> refs;
    QStringList forecast;
    HandoffTeam preview;
    bool rerun = false;
    explicit ImpactDialog(QWidget* parent);
    void fill(const HandoffTeam& team, int row, const QStringList& details);
    void linkChoices(const HandoffTeam& team, int row, const IntegrationReport* report, bool current);
    void updateNavigation(int index);
    bool linksEdited(const HandoffTeam& team, int row) const;
    void showTrace(const HandoffTeam& team, int row);
    void apply(HandoffTeam& team, int row, RerunSelection& selection) const;
};

ImpactDialog::ImpactDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Impact and evidence…"));
    resize(840, 560);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    tabs->addTab(paths, tr("Dependency paths"));
    auto* panel = new QWidget;
    auto* changeLayout = new QVBoxLayout(panel);
    changeLayout->addWidget(changes, 2);
    trace->setObjectName("impactTrace");
    trace->setReadOnly(true);
    changeLayout->addWidget(trace, 1);
    relink->setObjectName("impactRelink");
    relink->setAutoDefault(false);
    relink->hide();
    nextLink->setObjectName("impactNextLink");
    nextLink->setAutoDefault(false);
    nextLink->hide();
    auto* navigation = new QHBoxLayout;
    navigation->addWidget(relink);
    navigation->addWidget(nextLink);
    navigation->addStretch();
    changeLayout->addLayout(navigation);
    tabs->addTab(panel, tr("Changes"));
    tabs->addTab(findings, tr("Confirm related calls"));
    auto* history = new QPlainTextEdit;
    history->setObjectName("impactHistory");
    history->setReadOnly(true);
    tabs->addTab(history, tr("Before and now"));
    layout->addWidget(pin);
    reopen->setObjectName("impactReopen");
    layout->addWidget(reopen);
    auto* actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* plan = actions->addButton(tr("Plan reruns…"), QDialogButtonBox::ActionRole);
    plan->setObjectName("impactRerun");
    layout->addWidget(actions);
    connect(actions, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(actions, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(plan, &QPushButton::clicked, this, [this] { rerun = true; accept(); });
}

void ImpactDialog::fill(const HandoffTeam& team, int row, const QStringList& details) {
    auto* label = new QLabel(title(team.source.items.at(row)));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    static_cast<QVBoxLayout*>(layout())->insertWidget(0, label);
    reopen->setChecked(team.checks.value(row).reopen);
    forecast = showPaths(paths, team, row);
    QStringList lines;
    const auto old = team.accepted.details.value(row);
    if (team.accepted.time.isValid()) {
        lines << team.accepted.time.toString(Qt::ISODate) << old << tr("Changes") << delta(old, details);
    }
    lines << tr("Current") << details;
    const auto rules = team.checks.value(row);
    for (const auto& ref : rules.links) {
        lines << changeName(ref);
    }
    if (team.forecasts.contains(row)) {
        lines << tr("Dependency paths") << delta(team.forecasts.value(row), forecast);
    }
    findChild<QPlainTextEdit*>("impactHistory")->setPlainText(lines.join(u'\n'));
}

void ImpactDialog::linkChoices(const HandoffTeam& team, int row, const IntegrationReport* report, bool current) {
    preview = team;
    refs = showChanges(changes, team, row, report, current);
    firstOutdated = static_cast<int>(report && current ? report->items.size() : refs.size());
    for (int i = firstOutdated; i < refs.size(); ++i) {
        const int range = replacementRange(*report, refs.at(i));
        if (range >= 0) replacements.insert(i, range);
    }
    const auto refresh = [this, &team, row] { showTrace(team, row); };
    connect(changes, &QTreeWidget::currentItemChanged, this, refresh);
    connect(changes, &QTreeWidget::itemChanged, this, [this, row, refresh](QTreeWidgetItem* item, int column) {
        if (column != 0) return;
        const int index = changes->indexOfTopLevelItem(item);
        if (index < 0) return;
        const auto& link = refs.at(index);
        auto& links = preview.checks[row].links;
        if (item->checkState(0) == Qt::Checked) {
            if (!links.contains(link)) links.append(link);
        } else {
            links.removeAll(link);
        }
        const QSignalBlocker blocker(changes);
        item->setText(2, ownersOf(preview, link));
        refresh();
    });
    connect(relink, &QPushButton::clicked, this, [this] {
        const int index = changes->indexOfTopLevelItem(changes->currentItem());
        const int next = replacements.value(index, -1);
        if (next < 0) return;
        changes->topLevelItem(index)->setCheckState(0, Qt::Unchecked);
        changes->topLevelItem(next)->setCheckState(0, Qt::Checked);
        changes->setCurrentItem(changes->topLevelItem(next));
        changes->setFocus();
    });
    connect(nextLink, &QPushButton::clicked, this, [this] {
        changes->setCurrentItem(changes->topLevelItem(nextOutdated));
        changes->setFocus();
    });
    changes->setCurrentItem(changes->topLevelItem(firstOutdated < refs.size() ? firstOutdated : 0));
}

void ImpactDialog::updateNavigation(int index) {
    int count = 0;
    int target = -1;
    for (int i = firstOutdated; i < refs.size(); ++i) {
        if (changes->topLevelItem(i)->checkState(0) != Qt::Checked) continue;
        ++count;
        if (target < 0 || (target <= index && i > index)) target = i;
    }
    nextOutdated = target;
    nextLink->setVisible(count > 0);
    nextLink->setEnabled(target >= 0 && target != index);
    nextLink->setText(tr("Next changed link (%1)").arg(count));
}

bool ImpactDialog::linksEdited(const HandoffTeam& team, int row) const {
    const auto original = team.checks.value(row).links;
    const auto selected = preview.checks.value(row).links;
    if (original == selected) return false;
    if (original.size() != selected.size()) return true;
    for (const auto& link : original) {
        if (!selected.contains(link)) return true;
    }
    return false;
}

void ImpactDialog::showTrace(const HandoffTeam& team, int row) {
    auto* item = changes->currentItem();
    const int index = changes->indexOfTopLevelItem(item);
    const int next = replacements.value(index, -1);
    updateNavigation(index);
    relink->setVisible(next >= 0);
    if (index < 0) return trace->clear();

    QStringList lines;
    const auto& ref = refs.at(index);
    constexpr int kShortVersion = 12;
    const bool checked = item->checkState(0) == Qt::Checked;
    if (next >= 0) {
        const auto& fresh = refs.at(next);
        const auto* target = changes->topLevelItem(next);
        relink->setEnabled(checked && target->checkState(0) == Qt::Unchecked);
        lines << tr("Previous destination") + QStringLiteral(" · ") + ref.destinationTree.left(kShortVersion) + u' ' + rangeName(ref)
              << tr("Current destination") + QStringLiteral(" · ") + fresh.destinationTree.left(kShortVersion) + u' ' + rangeName(fresh)
              << target->text(1);
    } else {
        lines << changeName(ref) << ref.destinationTree.left(kShortVersion) + QStringLiteral(" · ") + item->text(1);
        if (index >= firstOutdated) lines << tr("No unique match. Compare the files in Worktrees and select the range manually.");
    }
    if (linksEdited(team, row)) {
        lines << tr("Preview only. Choose OK, then Save requirements.");
    }
    lines << impactText(preview, ref);
    trace->setPlainText(lines.join(u'\n'));
}

void ImpactDialog::apply(HandoffTeam& team, int row, RerunSelection& selection) const {
    auto& rule = team.checks[row];
    rule.reopen = reopen->isChecked();
    if (linksEdited(team, row)) rule.links = preview.checks.value(row).links;
    rule.integration |= !rule.links.isEmpty();
    auto& calls = team.findings[row];
    calls.clear();
    for (int i = 0; i < findings->count(); ++i) {
        if (findings->item(i)->checkState() == Qt::Checked) {
            calls.append(findings->item(i)->text());
        }
    }
    if (pin->isChecked()) {
        team.forecasts[row] = forecast;
    }
    if (rerun) {
        for (int i = 0; i < paths->topLevelItemCount(); ++i) {
            const auto* entry = paths->topLevelItem(i);
            const int number = entry->data(0, Qt::UserRole).toInt();
            if (number && entry->checkState(0) == Qt::Checked) {
                selection.receipts.append(number);
                selection.reasons[number] << title(team.source.items.at(row)) << entry->text(1) << calls;
            }
        }
    }
}

}  // namespace

QString impactText(const HandoffTeam& team, const ChangeRef& ref) {
    const auto impact = traceChange(team, ref);
    if (impact.rows.isEmpty()) return QDialog::tr("Unassigned");
    QStringList lines{QDialog::tr("Linked items")};
    for (int row : impact.rows) {
        lines << QStringLiteral("#%1 · %2").arg(row + 1).arg(title(team.source.items.at(row)));
    }
    const auto names = [&](const QList<int>& parts) {
        QStringList result;
        for (int index : parts) result << team.parts.at(index).name;
        return result.isEmpty() ? QDialog::tr("Unassigned") : result.join(QStringLiteral(", "));
    };
    lines << QDialog::tr("Assignment") + QStringLiteral(" · ") + names(impact.owners);
    if (!impact.downstream.isEmpty()) {
        lines << QDialog::tr("Downstream assignments") + QStringLiteral(" · ") + names(impact.downstream);
    }
    if (!impact.trials.isEmpty()) {
        QStringList numbers;
        for (int id : impact.trials) numbers << QStringLiteral("#%1").arg(id);
        lines << QDialog::tr("Order trials") + QStringLiteral(" · ") + numbers.join(QStringLiteral(", "));
    }
    return lines.join(u'\n');
}

bool reviewImpact(QWidget* parent, HandoffTeam& team, int row, const IntegrationReport* report,
                  const Coordination* comparison, const QStringList& details, RerunSelection& selection,
                  bool reportCurrent, ImpactPage page) {
    ImpactDialog dialog(parent);
    dialog.linkChoices(team, row, report, reportCurrent);
    if (page == ImpactPage::Changes) {
        dialog.tabs->setCurrentWidget(dialog.changes->parentWidget());
        dialog.changes->setFocus();
    }
    showFindings(dialog.findings, team, row, comparison);
    dialog.fill(team, row, details);
    QObject::connect(qobject_cast<QDialog*>(parent), &QDialog::finished, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    dialog.apply(team, row, selection);
    return true;
}

void shareChangedItems(QWidget* parent, const HandoffTeam& team, const QMap<int, QStringList>& details) {
    QDialog dialog(parent);
    dialog.setWindowTitle(QDialog::tr("Share changes…"));
    dialog.resize(740, 460);
    auto* layout = new QVBoxLayout(&dialog);
    auto* list = new QListWidget;
    layout->addWidget(list);
    for (auto it = details.cbegin(); it != details.cend(); ++it) {
        const auto diff = delta(team.accepted.details.value(it.key()), it.value());
        const QString number = QStringLiteral("#%1 ").arg(it.key() + 1);
        for (const auto& field : diff) {
            auto* item = new QListWidgetItem(number + title(team.source.items.at(it.key())) + u'\n' + field, list);
            item->setData(Qt::UserRole, number + field);
            item->setCheckState(Qt::Unchecked);
        }
    }
    auto* preview = new QPlainTextEdit;
    preview->setReadOnly(true);
    layout->addWidget(preview);
    auto* actions = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* copy = actions->addButton(QDialog::tr("Copy"), QDialogButtonBox::AcceptRole);
    copy->setEnabled(false);
    layout->addWidget(actions);
    QObject::connect(list, &QListWidget::itemChanged, &dialog, [=] {
        QStringList lines;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked) {
                lines << list->item(i)->data(Qt::UserRole).toString();
            }
        }
        preview->setPlainText(lines.join(QStringLiteral("\n\n")));
        copy->setEnabled(!lines.isEmpty());
    });
    QObject::connect(actions, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(actions, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(qobject_cast<QDialog*>(parent), &QDialog::finished, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        QApplication::clipboard()->setText(preview->toPlainText());
    }
}

}  // namespace je
