#include "ui/AgentHandoffDialog.h"
#include "ui/WorkflowLink.h"

#include "core/HandoffGaps.h"
#include "core/LspTypes.h"
#include "core/ReviewComments.h"
#include "core/Settings.h"
#include "core/WorktreeComparison.h"
#include "ui/TestsPanel.h"
#include "ui/HandoffImpactView.h"
#include "ui/SequenceCheckDialog.h"
#include "ui/SequenceRuns.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

using Dialog = AgentHandoffDialog;
using Kind = HandoffItem::Kind;

QString decisionName(HandoffDecision decision) {
    switch (decision) {
    case HandoffDecision::Accepted: return Dialog::tr("Accept this version");
    case HandoffDecision::Revise: return Dialog::tr("Needs changes");
    case HandoffDecision::TakeOver: return Dialog::tr("Take over myself");
    default: return Dialog::tr("Pending");
    }
}

QString itemName(const HandoffItem& item) {
    return item.kind == Kind::Criterion ? item.body : item.title;
}

struct Assessment {
    const HandoffHistory& history;
    const ReviewCommentStore& comments;
    const TestsPanel& tests;
    const IntegrationReport* report;
    QString tree;
    bool current;

    QStringList partGaps(const HandoffTeam& work, int index) const;
    QStringList gaps(const HandoffTeam& work, int row, int recipient = -1) const;
    std::optional<QStringList> forOwner(const HandoffTeam& work, int row, int owner) const;
    RemainingWork remaining(const HandoffTeam& work, int owner) const;
    QStringList evidence(const HandoffTeam& work) const;
    QStringList details(const HandoffTeam& work, int row) const;
    QMap<int, QStringList> snapshot(const HandoffTeam& work) const;
};

QStringList Assessment::partGaps(const HandoffTeam& work, int index) const {
    const auto& part = work.parts.at(index);
    auto gaps = work.blockers(index, history, tree);
    if (work.scopePending(index)) gaps << Dialog::tr("Confirm the updated scope.");
    const auto requireTests = [&] {
        if (!tests.handoffVerified(part.testKey(), tree)) {
            gaps << Dialog::tr("Run all targets on this version.");
            gaps << tests.handoffGaps(part.testKey(), tree, false, false);
        }
    };
    if (part.role == PartRole::Self) {
        if (part.localTests) requireTests();
        if (tree.isEmpty() || tree != part.confirmed) {
            gaps << Dialog::tr("Confirm this part in the work plan.");
        }
        return gaps;
    }
    const auto* receipt = history.find(part.receipt);
    if (!receipt) {
        gaps << (part.receipt ? Dialog::tr("Source expired") : Dialog::tr("Not yet pasted"));
        return gaps;
    }
    if (!receipt->acceptedFor(tree, tests.handoffRevision(part.receipt))) {
        gaps << (receipt->missingPoint ? Dialog::tr("No checkpoint for this handoff")
                                      : Dialog::tr("Check acceptance for #%1").arg(part.receipt));
    }
    for (int id : receipt->activeComments()) {
        const auto* comment = comments.find(id);
        if (!comment || !comment->handled) {
            gaps << Dialog::tr("Open or missing comment #%1").arg(id);
        }
    }
    if (receipt->needsTests()) requireTests();
    return gaps;
}

QStringList Assessment::gaps(const HandoffTeam& work, int row, int recipient) const {
    const auto checks = work.checks.value(row);
    const auto& item = work.source.items.at(row);
    QStringList result;
    bool found = false;
    bool hasCases = false;
    int peers = 0;
    for (int index : work.owners(row)) {
        const auto& part = work.parts.at(index);
        peers += part.role == PartRole::Review;
        if (!work.selected.contains(index) || (recipient >= 0 && recipient != index)) continue;
        found = true;
        const auto* receipt = history.find(part.receipt);
        if ((part.localTests || (receipt && receipt->needsTests())) && (!item.nodeId.isEmpty() || checks.reproduction || checks.coverage)) {
            hasCases = true;
            result.append(tests.handoffGaps(part.testKey(), tree, checks.reproduction, checks.coverage, part.target(item.nodeId)));
        }
        if (work.missingLink(index, row)) {
            result << Dialog::tr("Missing link");
        }
    }
    if (!found) {
        return {Dialog::tr("Unassigned")};
    }
    if (item.commentId) {
        const auto* comment = comments.find(item.commentId);
        if (!comment || !comment->handled) {
            result << Dialog::tr("Open or missing comment #%1").arg(item.commentId);
        }
    }
    if (!hasCases && (checks.coverage || checks.reproduction || item.kind == Kind::Failure)) {
        result << Dialog::tr("No local test cases");
    }
    for (const auto& order : checks.orders) {
        const auto review = tests.sequences()->review(order, tree);
        for (const auto& gap : review.gaps) result << QStringLiteral("#%1 · %2").arg(order.before).arg(gap);
    }
    if (checks.reopen) {
        result << Dialog::tr("Reopened for review");
    }
    for (const auto& question : work.questions) {
        if (recipient < 0 && question.rows.contains(row) && question.answer.trimmed().isEmpty()) {
            result << Dialog::tr("Awaiting clarification: %1").arg(question.question);
        }
    }
    if (checks.integration && (!current || !report || !satisfiesChanges(*report, checks.links))) {
        result << Dialog::tr("Check selected changes in Worktrees.");
    }
    if ((checks.peers || peers >= 2) && !work.resolved(row, tree, history)) {
        result << Dialog::tr("Resolve the reviews first.");
    }
    result.removeDuplicates();
    return result;
}

std::optional<QStringList> Assessment::forOwner(const HandoffTeam& work, int row, int owner) const {
    if (owner < 0 || owner >= work.parts.size() || work.checks.value(row).owner != owner
        || !work.parts.at(owner).rows.contains(row) || !work.selected.contains(owner)) return {};
    const auto all = gaps(work, row);
    if (all.isEmpty()) return {};
    auto reasons = gaps(work, row, owner);
    reasons.removeIf([&](const auto& reason) { return !all.contains(reason); });
    const auto open = [row](const Clarification& question) {
        return question.rows.contains(row) && question.answer.trimmed().isEmpty();
    };
    if (reasons.isEmpty() && !std::any_of(work.questions.cbegin(), work.questions.cend(), open)) return {};
    return reasons;
}

RemainingWork Assessment::remaining(const HandoffTeam& work, int owner) const {
    RemainingWork result;
    result.tree = tree;
    auto* runs = tests.sequences();
    for (int i = 0; i < work.source.items.size(); ++i) {
        const auto reasons = forOwner(work, i, owner);
        if (!reasons) continue;
        result.reasons.insert(i, *reasons);
        const int session = work.source.items.at(i).sequenceSession;
        if (session && runs->current(session, tree)) result.observations.insert(session);
        const auto rule = work.checks.value(i);
        for (const auto& order : rule.orders) {
            const auto failed = runs->failureForReturn(order, tree);
            if (failed.session > 0) result.trials.insert(order.after, failed);
        }
    }
    return result;
}

QStringList Assessment::details(const HandoffTeam& work, int row) const {
    QStringList result{itemName(work.source.items.at(row))};
    const auto rule = work.checks.value(row);
    for (const int index : work.owners(row)) {
        if (!work.selected.contains(index)) {
            continue;
        }
        const auto& part = work.parts.at(index);
        result << QStringLiteral("%1 · #%2").arg(part.name).arg(part.receipt);
        if (part.receipt && !history.find(part.receipt)) {
            result << Dialog::tr("Source expired");
        }
        if (const auto* receipt = history.find(part.receipt); part.localTests || (receipt && receipt->needsTests())) {
            result << tests.handoffSummary(part.testKey());
        }
    }
    for (const auto& order : rule.orders) result << tests.sequences()->review(order, tree).details;
    for (const auto& ref : rule.links) {
        const int index = report && current ? matchingChange(*report, ref) : -1;
        const auto status = index < 0 ? Dialog::tr("Version changed")
            : report->items.at(index).satisfied() ? Dialog::tr("Confirmed") : Dialog::tr("Needs changes");
        result << QStringLiteral("%1 · %2 · %3 · %4").arg(QDir(ref.source).dirName(), ref.path).arg(ref.targetStart + 1).arg(status);
    }
    for (const auto& question : work.questions) {
        if (question.rows.contains(row)) {
            result << Dialog::tr("Revision %1 · %2").arg(question.revision).arg(question.question);
        }
    }
    result << work.findings.value(row);
    result << gaps(work, row);
    return result;
}

QMap<int, QStringList> Assessment::snapshot(const HandoffTeam& work) const {
    QMap<int, QStringList> result;
    for (int row = 0; row < work.source.items.size(); ++row) {
        const auto owners = work.owners(row);
        if (owners.isEmpty() || std::any_of(owners.cbegin(), owners.cend(), [&](int index) { return work.selected.contains(index); })) {
            result.insert(row, details(work, row));
        }
    }
    return result;
}

QStringList Assessment::evidence(const HandoffTeam& work) const {
    QStringList evidence{tree};
    for (int i = 0; i < work.parts.size(); ++i) {
        if (!work.selected.contains(i)) {
            continue;
        }
        const auto& part = work.parts.at(i);
        evidence << part.name << QString::number(part.identity) << QString::number(part.testKey()) << part.confirmed
                 << tests.handoffSummary(part.testKey()) << QString::number(tests.handoffRevision(part.testKey()));
        if (const auto* receipt = history.find(part.receipt)) {
            evidence << receipt->decidedAt.toString(Qt::ISODateWithMs) << QString::number(tests.handoffRevision(part.receipt));
        }
        evidence.append(partGaps(work, i));
    }
    for (int i = 0; i < work.source.items.size(); ++i) {
        const auto check = work.checks.value(i);
        evidence << QStringLiteral("%1%2%3%4").arg(check.integration).arg(check.reproduction).arg(check.coverage).arg(check.peers);
        evidence.append(details(work, i));
        evidence << QString::number(check.owner);
        for (const auto& link : check.links) {
            evidence << link.pinnedVersions << link.destinationTree << link.path << link.source << QString::number(link.baseStart);
        }
        const auto decisions = work.decisions.value(i);
        if (!decisions.isEmpty()) {
            evidence << decisions.last().time.toString(Qt::ISODateWithMs);
        }
    }
    if (report) {
        evidence << report->base << report->leftTree << report->rightTree << report->tree << QString::number(current);
        for (const auto& entry : report->items) {
            evidence << entry.path << entry.reason << QString::number(static_cast<int>(entry.decision));
        }
    }
    return evidence;
}

struct Check : QDialog {
    enum Field { Name, Changes, Reproduction, Coverage, Peers, Gaps };
    HandoffTeam work;
    Assessment assessment;
    QListWidget* parts = new QListWidget;
    QTreeWidget* rows = new QTreeWidget;
    QPlainTextEdit* summary = new QPlainTextEdit;
    QComboBox* owner = new QComboBox;
    QComboBox* choice = new QComboBox;
    QPushButton* save = nullptr;
    QPushButton* send = nullptr;
    QPushButton* reviewLinks = new QPushButton;
    QList<int> affectedRows;
    int lastReviewed = -1;
    int jump = 0;
    int trial = 0;
    bool tests = false;
    bool returning = false;
    bool requirementsOnly = false;
    RerunSelection reruns;
    const Coordination* comparison = nullptr;
    void impactTools(QVBoxLayout* layout);
    void openImpact(ImpactPage page);
    void refreshLinks();
    bool ready = false;
    int selectedRow() const { return rows->indexOfTopLevelItem(rows->currentItem()); }
    HandoffDecision decision() const { return static_cast<HandoffDecision>(choice->currentData().toInt()); }
    Check(Dialog* parent, const HandoffTeam& team, Assessment data);
    void buttons(QVBoxLayout* layout);
    void refresh();
    void fillOwners();
    void updateOwner(int index);
    void toggle(QTreeWidgetItem* entry);
};

Check::Check(Dialog* parent, const HandoffTeam& team, Assessment data)
    : QDialog(parent), work(team), assessment(data) {
    setWindowTitle(tr("Check integration…"));
    resize(950, 700);
    auto* layout = new QVBoxLayout(this);
    parts->setObjectName("integrationParts");
    for (int i = 0; i < work.parts.size(); ++i) {
        auto* part = new QListWidgetItem(work.parts.at(i).name, parts);
        part->setCheckState(work.selected.contains(i) ? Qt::Checked : Qt::Unchecked);
    }
    parts->setCurrentRow(0);
    layout->addWidget(parts, 1);
    rows->setObjectName("integrationRows");
    rows->setHeaderLabels({tr("Draft item"), tr("Changes"), tr("Reproduction"), tr("Coverage"), tr("Reviews"), tr("Missing evidence")});
    rows->setColumnWidth(Name, 230);
    for (int row = 0; row < work.source.items.size(); ++row) {
        const auto rules = work.checks.value(row);
        auto* item = new QTreeWidgetItem(rows, {itemName(work.source.items.at(row))});
        item->setCheckState(Changes, rules.integration ? Qt::Checked : Qt::Unchecked);
        item->setCheckState(Reproduction, rules.reproduction ? Qt::Checked : Qt::Unchecked);
        item->setCheckState(Coverage, rules.coverage ? Qt::Checked : Qt::Unchecked);
        item->setCheckState(Peers, rules.peers ? Qt::Checked : Qt::Unchecked);
    }
    auto* hint = new QLabel(tr("Check the evidence required for each item. Choose who should handle shared gaps."));
    hint->setWordWrap(true);
    layout->addWidget(hint);
    layout->addWidget(rows, 2);
    layout->addWidget(owner);
    summary->setObjectName("teamSummary");
    summary->setReadOnly(true);
    layout->addWidget(summary, 2);
    reviewLinks->setObjectName("integrationNextLink");
    reviewLinks->setAutoDefault(false);
    layout->addWidget(reviewLinks, 0, Qt::AlignLeft);
    impactTools(layout);
    buttons(layout);
    connect(parts, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        const int index = parts->row(item);
        if (item->checkState() == Qt::Checked) work.selected.insert(index);
        else work.selected.remove(index);
        refresh();
        fillOwners();
    });
    connect(rows, &QTreeWidget::itemChanged, this, &Check::toggle);
    connect(rows, &QTreeWidget::currentItemChanged, this, &Check::fillOwners);
    connect(owner, &QComboBox::activated, this, &Check::updateOwner);
    connect(choice, &QComboBox::currentIndexChanged, this, &Check::refresh);
    rows->setCurrentItem(rows->topLevelItem(0));
    refresh();
    fillOwners();
}

void Check::buttons(QVBoxLayout* layout) {
    for (const auto value : {HandoffDecision::Revise, HandoffDecision::TakeOver, HandoffDecision::Accepted}) {
        choice->addItem(decisionName(value), static_cast<int>(value));
    }
    choice->setObjectName("integrationChoice");
    layout->addWidget(choice);
    auto* actions = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(actions);
    save = actions->button(QDialogButtonBox::Save);
    save->setObjectName("integrationSave");
    send = actions->addButton(tr("Return gaps"), QDialogButtonBox::ActionRole);
    auto* copy = actions->addButton(tr("Copy summary"), QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(summary->toPlainText()); });
    connect(send, &QPushButton::clicked, this, [this] { returning = true; accept(); });
    for (bool showTests : {false, true}) {
        auto* open = actions->addButton(showTests ? tr("Handoff tests") : tr("Open Handoff…"), QDialogButtonBox::ActionRole);
        connect(open, &QPushButton::clicked, this, [this, showTests] {
            if (parts->currentRow() >= 0) {
                const auto& part = work.parts.at(parts->currentRow());
                const int target = showTests ? part.testKey() : part.receipt;
                if (target < 0 || assessment.history.find(target)) {
                    jump = target;
                    tests = showTests;
                    accept();
                }
            }
        });
    }
    connect(actions, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(actions, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void Check::impactTools(QVBoxLayout* layout) {
    auto* bar = new QDialogButtonBox;
    layout->addWidget(bar);
    auto* impact = bar->addButton(tr("Impact and evidence…"), QDialogButtonBox::ActionRole);
    impact->setObjectName("integrationImpact");
    auto* orders = bar->addButton(tr("Order requirements…"), QDialogButtonBox::ActionRole);
    orders->setObjectName("integrationOrders");
    connect(orders, &QPushButton::clicked, this, [this] {
        const int row = selectedRow();
        if (row < 0 || rows->topLevelItem(row)->isHidden()) return;
        QList<SequenceRule> rules = work.checks.value(row).orders;
        if (!reviewOrders(this, assessment.tests.sequences(), rules, assessment.tree,
                          work.source.items.at(row).sequenceSession, trial, work.checks.value(row).reassignedAfter)) return;
        work.checks[row].orders = rules;
        if (trial) {
            requirementsOnly = true;
            accept();
            return;
        }
        refresh();
        fillOwners();
    });
    auto* keep = bar->addButton(tr("Save requirements"), QDialogButtonBox::ActionRole);
    keep->setObjectName("integrationKeep");
    auto* share = bar->addButton(tr("Share changes…"), QDialogButtonBox::ActionRole);
    connect(share, &QPushButton::clicked, this, [this] { shareChangedItems(this, work, assessment.snapshot(work)); });
    connect(keep, &QPushButton::clicked, this, [this] { requirementsOnly = true; accept(); });
    connect(impact, &QPushButton::clicked, this, [this] { openImpact(ImpactPage::Paths); });
    connect(reviewLinks, &QPushButton::clicked, this, [this] {
        if (affectedRows.isEmpty()) return;
        const auto it = std::upper_bound(affectedRows.cbegin(), affectedRows.cend(), lastReviewed);
        lastReviewed = it == affectedRows.cend() ? affectedRows.first() : *it;
        rows->setCurrentItem(rows->topLevelItem(lastReviewed));
        openImpact(ImpactPage::Changes);
    });
}

void Check::openImpact(ImpactPage page) {
    const int row = selectedRow();
    if (row < 0 || rows->topLevelItem(row)->isHidden()) {
        return;
    }
    const auto details = assessment.details(work, row);
    if (!reviewImpact(this, work, row, assessment.report, comparison, details, reruns, assessment.current, page)) {
        return;
    }
    if (!reruns.receipts.isEmpty()) {
        requirementsOnly = true;
        accept();
        return;
    }
    const QSignalBlocker block(rows);
    rows->topLevelItem(row)->setCheckState(Changes, work.checks.value(row).integration ? Qt::Checked : Qt::Unchecked);
    refresh();
    fillOwners();
}

void Check::refreshLinks() {
    affectedRows.clear();
    qsizetype pending = 0;
    for (int row = 0; row < rows->topLevelItemCount(); ++row) {
        auto* entry = rows->topLevelItem(row);
        if (entry->isHidden()) continue;
        const auto links = work.checks.value(row).links;
        const auto count = assessment.current && assessment.report ? outdatedLinks(*assessment.report, links).size() : 0;
        if (count > 0) {
            affectedRows.append(row);
            pending += count;
        }
        const auto total = links.isEmpty() ? QString() : QString::number(links.size());
        entry->setText(Changes, count ? tr("%1 changed").arg(count) : total);
    }
    reviewLinks->setText(tr("Review changed links… (%1)").arg(pending));
    reviewLinks->setVisible(pending > 0);
}

void Check::toggle(QTreeWidgetItem* entry) {
    const int i = rows->indexOfTopLevelItem(entry);
    auto& rule = work.checks[i];
    rule.integration = entry->checkState(Changes) == Qt::Checked;
    if (!rule.integration) {
        rule.links.clear();
    }
    rule.reproduction = entry->checkState(Reproduction) == Qt::Checked;
    rule.coverage = entry->checkState(Coverage) == Qt::Checked;
    rule.peers = entry->checkState(Peers) == Qt::Checked;
    refresh();
    fillOwners();
}

void Check::fillOwners() {
    const int row = selectedRow();
    owner->clear();
    owner->addItem(tr("Choose one recipient for this gap"), -1);
    for (int i : work.owners(row)) {
        const auto& part = work.parts.at(i);
        if (work.selected.contains(i) && assessment.history.find(part.receipt)) {
            owner->addItem(part.name, i);
        }
    }
    const int index = owner->findData(work.checks.value(row).owner);
    owner->setCurrentIndex(qMax(0, index));
    const bool valid = !assessment.tree.isEmpty() && (!assessment.report || assessment.current);
    send->setEnabled(valid && row >= 0 && !rows->topLevelItem(row)->isHidden() && index > 0
                     && assessment.forOwner(work, row, owner->currentData().toInt()).has_value());
}

void Check::updateOwner(int index) {
    const int row = selectedRow();
    if (row >= 0) {
        work.checks[row].owner = owner->itemData(index).toInt();
        fillOwners();
    }
}

void Check::refresh() {
    const QSignalBlocker block(rows);
    QStringList lines{tr("Saved version: %1").arg(assessment.tree)};
    ready = !assessment.tree.isEmpty() && !work.selected.isEmpty();
    if (assessment.report) {
        if (!assessment.current) {
            lines << tr("Version changed");
            ready = false;
        }
        for (const auto& change : assessment.report->items) {
            lines << (change.satisfied() ? QStringLiteral("[x] ") : QStringLiteral("[ ] "))
                + destinationRange(change.path, change.targetStart, change.targetCount);
            ready &= change.satisfied();
        }
    }
    for (int i = 0; i < work.parts.size(); ++i) {
        if (work.selected.contains(i)) {
            const auto gaps = assessment.partGaps(work, i);
            const auto& part = work.parts.at(i);
            lines << QStringLiteral("%1 · #%2 · %3").arg(part.name).arg(part.receipt).arg(gaps.isEmpty() ? tr("Confirmed") : gaps.join(u'\n'));
            ready &= gaps.isEmpty() && !part.rows.isEmpty();
        }
    }
    for (int i = 0; i < work.source.items.size(); ++i) {
        const auto owners = work.owners(i);
        const bool included = owners.isEmpty() || std::any_of(owners.cbegin(), owners.cend(), [this](int p) { return work.selected.contains(p); });
        auto* entry = rows->topLevelItem(i);
        entry->setHidden(!included);
        const auto rule = work.checks.value(i);
        if (included) {
            const auto gaps = assessment.gaps(work, i);
            for (const auto& order : rule.orders) {
                lines << assessment.tests.sequences()->review(order, assessment.tree).details;
            }
            const auto priorDetails = work.accepted.details.value(i);
            const bool changed = !priorDetails.isEmpty() && priorDetails != assessment.details(work, i);
            entry->setText(Name, (changed ? QStringLiteral("Δ ") : QString()) + itemName(work.source.items.at(i)));
            entry->setText(Gaps, gaps.join(QStringLiteral(" · ")));
            if (!gaps.isEmpty()) {
                lines << itemName(work.source.items.at(i)) + QStringLiteral(" · ") + gaps.join(u'\n');
                ready = false;
            }
        }
    }
    refreshLinks();
    const auto& prior = work.last;
    if (prior.time.isValid()) {
        lines << tr("Last decision: %1 · %2").arg(decisionName(prior.choice), prior.time.toString(Qt::ISODate));
        if (prior.tree != assessment.tree || prior.evidence != assessment.evidence(work) || !ready) {
            lines << tr("Recheck required");
        }
    }
    lines << tr("Next action: %1").arg(choice->currentText());
    summary->setPlainText(lines.join(u'\n'));
    save->setEnabled(decision() != HandoffDecision::Accepted || ready);
}

}  // namespace

QString AgentHandoffDialog::integrationOwner(const ChangeRef& ref) const {
    QStringList names;
    for (int row = 0; row < team_.source.items.size(); ++row) {
        const auto rule = team_.checks.value(row);
        if (!rule.links.contains(ref)) continue;
        const auto owners = team_.owners(row);
        for (int index : owners) {
            if (!owners.contains(rule.owner) || rule.owner == index) {
                const auto& name = team_.parts.at(index).name;
                if (!names.contains(name)) names.append(name);
            }
        }
    }
    return names.join(QStringLiteral(", "));
}

QString AgentHandoffDialog::integrationImpact(const ChangeRef& ref) const {
    return impactText(team_, ref);
}

void AgentHandoffDialog::setIntegration(const IntegrationReport& report) {
    if (pathKey(report.destination) != pathKey(project_) || project_ != queue_->project() || report.items.isEmpty()) {
        return;
    }
    integration_ = std::make_shared<IntegrationReport>(report);
    emit receiptsChanged();
    edit();
    notice_ = tr("Integration report attached. Open Check integration to verify it.");
    updatePreview();
    if (!team_.parts.isEmpty() && form_->isEnabled() && draft_.empty()) checkTeam();
}

void AgentHandoffDialog::sampleTeam(std::function<void(const QString&, bool)> ready) {
    setBusy(true);
    sampleSaved(this, [this, generation = generation_, ready = std::move(ready)](const QString& tree, IntegrationFreshness valid) {
        if (generation_ != generation || !isVisible()) return;
        setBusy(false);
        teamTree_ = tree;
        ready(tree, valid.current());
    });
}

void AgentHandoffDialog::sampleSaved(QObject* context, std::function<void(const QString&, IntegrationFreshness)> ready) {
    if (!queue_->hasProject() || project_ != queue_->project()) return ready({}, {});
    auto tree = std::make_shared<QString>();
    auto valid = std::make_shared<IntegrationFreshness>();
    auto available = std::make_shared<QList<Checkpoint>>();
    const auto folder = QDir(configDirectory()).filePath(QStringLiteral("checkpoints"));
    const auto report = integration_;
    queue_->run(this, [tree, valid, report, folder, available](const CheckpointStore& store, const QString&) {
        if (store.isValid()) {
            bool incomplete = false;
            QString error;
            *available = checkpoints(store);
            const auto result = snapshotTree(store, &error, &incomplete);
            if (!incomplete && error.isEmpty()) {
                *tree = result;
                if (report && report->tree == result) *valid = checkIntegrationVersions(*report, folder);
            }
        }
    }, [this, tree, valid, available, guard = QPointer(context), report, ready = std::move(ready)] {
        if (!guard) return;
        if (!tree->isEmpty() && history_.checkSources(*available)) {
            updateHistory();
            emit receiptsChanged();
        }
        const auto sampled = unsaved_ && unsaved_() ? QString() : *tree;
        ready(sampled, !sampled.isEmpty() && report == integration_ ? *valid : IntegrationFreshness());
    });
}

void WorkflowLink::sample(QObject* context, std::function<void(WorkflowSnapshot)> done) {
    if (!dialog_) return done({});
    dialog_->sampleSaved(context, [guard = QPointer(this), done = std::move(done)](const QString& tree, IntegrationFreshness valid) {
        if (!guard) return;
        WorkflowSnapshot snapshot{tree, valid};
        if (const auto& report = guard->dialog_->integration_) {
            snapshot.integration = *report;
            snapshot.sources << report->roots.at(0).path << report->roots.at(1).path;
            for (const auto& item : report->items) {
                if (!item.satisfied()) snapshot.pending << item.path;
            }
            snapshot.pending.removeDuplicates();
        }
        done(std::move(snapshot));
    });
}

WorkflowEvidence WorkflowLink::evidence(const QString& id, const WorkflowSnapshot& sample) const {
    WorkflowEvidence evidence;
    if (!dialog_ || !linked(id)) return evidence;
    const auto& team = dialog_->team_;
    const auto& tests = *dialog_->tests_;
    const Assessment assessment{dialog_->history_, *dialog_->comments_, tests, dialog_->integration_.get(),
                                sample.tree, sample.freshness.current()};
    evidence.gaps = issues(id);
    QSet<int> owners;
    const auto rows = assignments_.rows.value(id);
    for (int i = 0; i < team.source.items.size(); ++i) {
        if (!rows.contains(i)) continue;
        for (int owner : team.owners(i)) owners.insert(owner);
        evidence.gaps.append(assessment.gaps(team, i));
        evidence.details.append(assessment.details(team, i));
        const auto& rule = team.checks.value(i);
        if (rule.integration) evidence.usesIntegration = true;
        evidence.orders.append(rule.orders);
        if (const int number = team.source.items.at(i).commentId) {
            if (const auto* comment = dialog_->comments_->find(number))
                evidence.commentRounds.insert(number, comment->replyRevision);
        }
    }
    for (int i = 0; i < team.parts.size(); ++i) {
        if (!owners.contains(i)) continue;
        const auto& part = team.parts.at(i);
        evidence.gaps.append(assessment.partGaps(team, i));
        evidence.owners << part.name;
        evidence.details << part.name << QString::number(part.identity) << QString::number(part.testKey())
                         << QString::number(tests.handoffRevision(part.testKey())) << part.confirmed;
        if (const auto* receipt = dialog_->history_.find(part.receipt)) {
            evidence.receipts << part.receipt;
            evidence.reviews.insert(part.receipt, receipt->decidedAt);
            evidence.details << receipt->terminal << receipt->decidedAt.toString(Qt::ISODateWithMs);
            evidence.owners.last().append(QStringLiteral(" · %1 · #%2").arg(receipt->terminal).arg(part.receipt));
        }
    }
    evidence.gaps.removeDuplicates();
    return evidence;
}

WorkflowEvidence WorkflowLink::recheckRetired(WorkflowEvidence proof, const QString& tree, bool takenOver) const {
    proof.gaps.clear();
    for (auto it = proof.commentRounds.begin(); it != proof.commentRounds.end(); ++it) {
        const auto* comment = dialog_->comments_->find(it.key());
        if (!comment || !comment->handled) proof.gaps << tr("Open or missing comment #%1").arg(it.key());
        if (comment) it.value() = comment->replyRevision;
    }
    for (const auto& order : std::as_const(proof.orders)) proof.gaps.append(dialog_->tests_->sequences()->review(order, tree).gaps);
    if (takenOver) {
        proof.receipts.clear();
        proof.reviews.clear();
        proof.owners = {tr("Local review")};
    }
    for (auto it = proof.reviews.cbegin(); it != proof.reviews.cend(); ++it) {
        const auto* receipt = dialog_->history_.find(it.key());
        if (!receipt || receipt->decidedAt != it.value() ||
            !receipt->acceptedFor(tree, dialog_->tests_->handoffRevision(it.key())))
            proof.gaps << tr("Recheck receipt #%1 or take over locally.").arg(it.key());
    }
    proof.gaps.removeDuplicates();
    return proof;
}

void AgentHandoffDialog::checkTeam() {
    if (team_.parts.isEmpty()) {
        notice_ = tr("Start with a draft of comments, tests or criteria.");
        updatePreview();
        return;
    }
    sampleTeam([this](const QString& tree, bool valid) { showTeamCheck(tree, valid); });
}

void AgentHandoffDialog::showTeamCheck(const QString& tree, bool integrationValid, int focusRow) {
    const auto revision = team_.revision();
    const auto report = integration_;
    Check dialog(this, team_, {history_, *comments_, *tests_, report.get(), tree, integrationValid});
    const auto comparison = comparison_;
    dialog.comparison = comparison.get();
    if (focusRow >= 0 && focusRow < dialog.rows->topLevelItemCount())
        dialog.rows->setCurrentItem(dialog.rows->topLevelItem(focusRow));
    connect(tests_->sequences(), &SequenceRuns::changed, &dialog, &QDialog::reject);
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    connect(comments_, &ReviewCommentStore::changed, &dialog, &QDialog::reject);
    connect(tests_, &TestsPanel::handoffChanged, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    // 只有直接套用的操作依賴快取。回交和記錄決定會重讀檔案，通知可能晚於取樣。
    // Only immediate actions rely on the cache. Returns and decisions resample because file events can arrive late.
    const bool applyNow = dialog.requirementsOnly || dialog.jump != 0;
    if (team_.revision() != revision || project_ != queue_->project() || report != integration_ ||
        (applyNow && tree != teamTree_)) {
        notice_ = tr("Evidence changed. Check acceptance again.");
        updatePreview();
        return;
    }
    if (!applyNow) {
        const auto evidence = dialog.assessment.evidence(dialog.work);
        if (dialog.returning) {
            checkGapDraft(std::move(dialog.work), dialog.selectedRow(), tree, evidence);
        } else {
            recordTeamDecision(std::move(dialog.work), {tree, evidence, dialog.decision(), {}, {}}, dialog.ready);
        }
        return;
    }
    team_ = std::move(dialog.work);
    team_.changed();
    if (dialog.requirementsOnly) {
        notice_ = tr("Requirements saved. Check acceptance again.");
        updatePreview();
        emit receiptsChanged();
        if (dialog.trial && tests_->sequences()->openTrial(dialog.trial)) {
            reject();
            emit testsRequested();
        } else if (!dialog.reruns.receipts.isEmpty()) {
            tests_->planReruns(dialog.reruns.receipts, dialog.reruns.reasons);
        }
        return;
    }
    if (dialog.jump < 0) {
        tests_->selectHandoff(dialog.jump);
        reject();
        emit testsRequested();
    } else {
        selectReceipt(dialog.jump);
        if (dialog.tests) openReceipt(dialog.jump, true);
    }
}

void AgentHandoffDialog::recordTeamDecision(HandoffTeam work, TeamDecision decision, bool ready) {
    sampleTeam([this, work = std::move(work), decision = std::move(decision), ready, revision = team_.revision(),
                report = integration_](const QString& latest, bool current) mutable {
        const Assessment after{history_, *comments_, *tests_, report.get(), latest, current};
        const bool accepting = decision.choice == HandoffDecision::Accepted;
        if (latest != decision.tree || revision != team_.revision() || project_ != queue_->project() ||
            report != integration_ || decision.evidence != after.evidence(work) || (accepting && (!ready || latest.isEmpty()))) {
            notice_ = tr("Evidence changed. Check acceptance again.");
            updatePreview();
            return;
        }
        decision.time = QDateTime::currentDateTime();
        decision.details = after.snapshot(work);
        work.last = std::move(decision);
        if (accepting) work.accepted = work.last;
        team_ = std::move(work);
        team_.changed();
        notice_ = tr("Recorded: %1").arg(decisionName(team_.last.choice));
        emit receiptsChanged();
        updatePreview();
    });
}

void AgentHandoffDialog::checkGapDraft(HandoffTeam work, int row, const QString& tree, const QStringList& evidence) {
    // 檔案通知可能晚於取樣，回交前重新讀取存檔內容，並核對視窗中看過的證據。
    // A file event can arrive after the snapshot. Recheck saved content and the evidence seen in the dialog.
    sampleTeam([this, work = std::move(work), row, tree, evidence, revision = team_.revision(),
                report = integration_](const QString& latest, bool current) mutable {
        const Assessment after{history_, *comments_, *tests_, report.get(), latest, current};
        if (latest.isEmpty() || latest != tree || revision != team_.revision() || project_ != queue_->project() ||
            report != integration_ || (report && !current) || evidence != after.evidence(work)) {
            notice_ = tr("Evidence changed. Check acceptance again.");
            updatePreview();
            return;
        }
        team_ = std::move(work);
        team_.changed();
        returnGaps(row, latest, current);
    });
}

void AgentHandoffDialog::returnGaps(int row, const QString& tree, bool current) {
    if (!draft_.empty()) {
        notice_ = tr("Clear the draft to prepare a different part.");
        updatePreview();
        return;
    }
    const int index = team_.checks.value(row).owner;
    if (index < 0 || index >= team_.parts.size() || !team_.selected.contains(index)) return;
    const auto& part = team_.parts.at(index);
    const auto* receipt = history_.find(part.receipt);
    if (!receipt) return;
    const Assessment assessment{history_, *comments_, *tests_, integration_.get(), tree, current};
    draft_ = gapDraft(team_, index, current ? integration_.get() : nullptr, assessment.remaining(team_, index));
    if (draft_.empty()) {
        notice_ = tr("No remaining issues for this assignment.");
        updatePreview();
        return;
    }
    verification_ = tests_->handoffSummary(receipt->number);
    verificationRevision_ = tests_->handoffRevision(receipt->number);
    activeVersion_ = tree;
    gapsUnchanged_ = [this, report = integration_, tree, current, revision = team_.revision(), evidence = assessment.evidence(team_)] {
        if (report != integration_ || team_.revision() != revision || (unsaved_ && unsaved_())) return false;
        const Assessment latest{history_, *comments_, *tests_, report.get(), tree, current};
        return evidence == latest.evidence(team_);
    };
    notice_ = tr("Select only the issues to return to %1.").arg(part.name);
    populate();
    refreshTargets();
}

}  // namespace je
