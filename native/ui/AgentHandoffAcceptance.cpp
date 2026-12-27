#include "ui/AgentHandoffDialog.h"

#include "core/ReviewComments.h"
#include "ui/TestsPanel.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace je {

namespace {

using Decision = HandoffDecision;
enum Action { Review = QDialog::Accepted + 1, Tests };

QString decisionText(Decision decision) {
    switch (decision) {
    case Decision::Accepted: return AgentHandoffDialog::tr("Accept this version");
    case Decision::Revise: return AgentHandoffDialog::tr("Needs changes");
    case Decision::TakeOver: return AgentHandoffDialog::tr("Take over myself");
    default: return AgentHandoffDialog::tr("Pending");
    }
}

struct Assessment {
    HandoffReceipt item;
    QString tree;
    TestsPanel* tests;
    ReviewCommentStore* comments;
    int revision;
    QListWidget* checks = new QListWidget;
    QPlainTextEdit* report = new QPlainTextEdit;
    QComboBox* decision = new QComboBox;
    QPushButton* save = nullptr;
    QCheckBox* inspected = nullptr;

    bool linkedPass(const HandoffCriterion& condition) const;
    bool verified() const;
    bool eligible() const;
    void update() const;
    void build(QDialog& dialog);
    void addChecks(QVBoxLayout* layout);
    QList<int> passed() const;
    Decision choice() const { return static_cast<Decision>(decision->currentData().toInt()); }
};

bool Assessment::linkedPass(const HandoffCriterion& condition) const {
    if (condition.commentId) {
        const auto* comment = comments->find(condition.commentId);
        return comment && comment->handled;
    }
    return tests->handoffPassed(item.number, condition.nodeId, tree);
}

int openCount(const HandoffReceipt& item, const ReviewCommentStore* comments) {
    int count = 0;
    for (int id : item.activeComments()) {
        const auto* comment = comments->find(id);
        count += !comment || !comment->handled;
    }
    return count;
}

bool Assessment::verified() const {
    return !item.needsTests() || tests->handoffVerified(item.number, tree);
}

QList<int> Assessment::passed() const {
    QList<int> result;
    for (int i = 0; i < checks->count(); ++i) {
        const int index = checks->item(i)->data(Qt::UserRole).toInt();
        const auto& condition = item.criteria.at(index);
        if (condition.commentId || !condition.nodeId.isEmpty() ? linkedPass(condition) : checks->item(i)->checkState() == Qt::Checked) {
            result.append(index);
        }
    }
    return result;
}

bool Assessment::eligible() const {
    return !tree.isEmpty() && item.inspected.tree == tree && item.inspected.unseen == 0 && !openCount(item, comments) &&
           verified() && passed().size() == checks->count() && inspected->isChecked();
}

void Assessment::update() const {
    const auto& review = item.inspected;
    const auto done = passed();
    const auto summary = tests->handoffSummary(item.number);
    QStringList lines{AgentHandoffDialog::tr("Handoff #%1 · %2").arg(item.number).arg(item.terminal)};
    if (item.point) {
        lines << AgentHandoffDialog::tr("Baseline: %1").arg(item.point->tree);
    }
    if (!tree.isEmpty()) {
        lines << AgentHandoffDialog::tr("Saved version: %1").arg(tree);
    }
    if (tree.isEmpty() || tree != review.tree || review.unseen < 0) {
        lines << AgentHandoffDialog::tr("Save all changes and review the full handoff to verify this version.");
    } else {
        lines << AgentHandoffDialog::tr("Unseen: %1 · Outside scope: %2 · Recheck: %3").arg(review.unseen).arg(review.outside).arg(review.reconsider);
    }
    lines << AgentHandoffDialog::tr("Open or missing comments: %1").arg(openCount(item, comments));
    lines << (item.needsTests() ? (summary.isEmpty() ? AgentHandoffDialog::tr("Not verified") : summary) : AgentHandoffDialog::tr("No tests selected"));
    if (!verified()) {
        lines << AgentHandoffDialog::tr("Run all targets on this version.");
    }
    if (item.decidedAt.isValid()) {
        lines << AgentHandoffDialog::tr("Last decision: %1 · %2").arg(decisionText(item.decision), item.decidedAt.toString(Qt::ISODate));
        if (item.decision == Decision::Accepted && (!item.acceptedFor(tree, revision) || !eligible())) {
            lines << AgentHandoffDialog::tr("Recheck required");
        }
    }
    for (int i = 0; i < item.criteria.size(); ++i) {
        if (!item.activeCriterion(i)) continue;
        lines << (done.contains(i) ? QStringLiteral("[x] ") : QStringLiteral("[ ] ")) + item.criteria.at(i).text;
    }
    lines << AgentHandoffDialog::tr("Next action: %1").arg(decision->currentText());
    report->setPlainText(lines.join(u'\n'));
    save->setEnabled(choice() != Decision::Accepted || eligible());
}

void Assessment::addChecks(QVBoxLayout* layout) {
    checks->setObjectName(QStringLiteral("acceptanceChecks"));
    for (int i = 0; i < item.criteria.size(); ++i) {
        if (!item.activeCriterion(i)) continue;
        const auto& condition = item.criteria.at(i);
        auto* row = new QListWidgetItem(condition.text, checks);
        row->setData(Qt::UserRole, i);
        if (condition.commentId || !condition.nodeId.isEmpty()) {
            row->setFlags(row->flags() & ~Qt::ItemIsUserCheckable);
            row->setCheckState(linkedPass(condition) ? Qt::Checked : Qt::Unchecked);
            row->setToolTip(condition.commentId ? QStringLiteral("#%1").arg(condition.commentId) : condition.nodeId);
        } else {
            const bool checked = !item.recheck && !tree.isEmpty() && tree == item.decidedTree && item.checkedCriteria.contains(i);
            row->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        }
    }
    checks->setVisible(checks->count() > 0);
    layout->addWidget(checks);
    inspected = new QCheckBox(AgentHandoffDialog::tr("I checked the changes outside scope and the comments flagged for recheck."));
    const bool needsCheck = item.inspected.outside || item.inspected.reconsider;
    inspected->setVisible(needsCheck);
    inspected->setChecked(!needsCheck || item.acceptedFor(tree, revision));
    layout->addWidget(inspected);
}

void Assessment::build(QDialog& dialog) {
    dialog.setWindowTitle(AgentHandoffDialog::tr("Check acceptance"));
    dialog.resize(680, 480);
    auto* layout = new QVBoxLayout(&dialog);
    report->setObjectName(QStringLiteral("acceptanceSummary"));
    report->setReadOnly(true);
    layout->addWidget(report, 2);
    addChecks(layout);
    decision->setObjectName(QStringLiteral("handoffDecision"));
    for (const auto value : {Decision::Revise, Decision::TakeOver, Decision::Accepted}) {
        decision->addItem(decisionText(value), static_cast<int>(value));
    }
    decision->setCurrentIndex(decision->findData(static_cast<int>(item.decision == Decision::Pending ? Decision::Revise : item.decision)));
    layout->addWidget(decision);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    save = buttons->button(QDialogButtonBox::Save);
    save->setObjectName(QStringLiteral("handoffSaveDecision"));
    auto* copy = buttons->addButton(AgentHandoffDialog::tr("Copy summary"), QDialogButtonBox::ActionRole);
    if (item.point) {
        auto* review = buttons->addButton(AgentHandoffDialog::tr("Review Changes"), QDialogButtonBox::ActionRole);
        QObject::connect(review, &QPushButton::clicked, &dialog, [&dialog] { dialog.done(Action::Review); });
    }
    if (item.needsTests()) {
        auto* cases = buttons->addButton(AgentHandoffDialog::tr("Handoff tests"), QDialogButtonBox::ActionRole);
        QObject::connect(cases, &QPushButton::clicked, &dialog, [&dialog] { dialog.done(Action::Tests); });
    }
    layout->addWidget(buttons);
    QObject::connect(copy, &QPushButton::clicked, &dialog, [this] { QApplication::clipboard()->setText(report->toPlainText()); });
    QObject::connect(decision, &QComboBox::currentIndexChanged, &dialog, [this] { update(); });
    QObject::connect(checks, &QListWidget::itemChanged, &dialog, [this] { update(); });
    QObject::connect(inspected, &QCheckBox::toggled, &dialog, [this] { update(); });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    update();
}

}  // namespace

void AgentHandoffDialog::inspectSavedTree(std::function<void(const QString&)> done) {
    const auto tree = std::make_shared<QString>();
    const auto point = history_.current()->point;
    setBusy(true);
    queue_->run(this, [tree, point](const CheckpointStore& store, const QString&) {
        if (!store.isValid() || (point && !checkpoints(store).contains(*point))) {
            return;
        }
        QString error;
        bool incomplete = false;
        const auto sampled = snapshotTree(store, &error, &incomplete);
        if (!incomplete && error.isEmpty()) {
            *tree = sampled;
        }
    }, [this, generation = generation_, tree, done = std::move(done)] {
        if (generation == generation_ && isVisible()) {
            setBusy(false);
            done(unsaved_ && unsaved_() ? QString() : *tree);
        }
    });
}

void AgentHandoffDialog::assess() {
    if (const auto* receipt = history_.current()) {
        inspectSavedTree([this, number = receipt->number](const QString& tree) { showAssessment(number, tree); });
    }
}

void AgentHandoffDialog::showAssessment(int number, const QString& tree) {
    const auto* item = history_.find(number);
    if (!item) {
        return;
    }
    Assessment evidence{*item, tree, tests_, comments_, tests_->handoffRevision(number)};
    QDialog dialog(this);
    evidence.build(dialog);
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    connect(comments_, &ReviewCommentStore::changed, &dialog, &QDialog::reject);
    connect(tests_, &TestsPanel::handoffChanged, &dialog, [&dialog, number](int changed) {
        if (number == changed) {
            dialog.reject();
        }
    });
    const int action = dialog.exec();
    if (action == Action::Review || action == Action::Tests) {
        openReceipt(number, action == Action::Tests);
        return;
    }
    if (action != QDialog::Accepted) {
        return;
    }
    const auto choice = evidence.choice();
    const auto checked = evidence.passed();
    const int revision = evidence.revision;
    inspectSavedTree([this, number, tree, revision, choice, checked, plan = team_.revision(),
                      review = evidence.item.inspected](const QString& latest) {
        auto* receipt = history_.entry(number);
        if (!receipt || plan != team_.revision() || tree != latest || revision != tests_->handoffRevision(number) ||
            (choice == Decision::Accepted && (latest.isEmpty() || receipt->inspected != review || review.tree != latest ||
                                             review.unseen != 0 || openCount(*receipt, comments_) ||
                                             (receipt->needsTests() && !tests_->handoffVerified(number, latest))))) {
            notice_ = tr("Evidence changed. Check acceptance again.");
        } else {
            receipt->decide(choice, tree, revision, checked);
            notice_ = tr("Recorded: %1").arg(decisionText(choice));
            emit receiptsChanged();
        }
        updatePreview();
    });
}

}  // namespace je
