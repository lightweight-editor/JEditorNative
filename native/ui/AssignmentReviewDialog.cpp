#include "ui/AssignmentReviewDialog.h"

#include "core/HandoffTeam.h"
#include "ui/AgentHandoffDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

using Dialog = AgentHandoffDialog;

QString category(ScopeOverlap overlap) {
    switch (overlap) {
    case ScopeOverlap::BothEdit: return Dialog::tr("Both edit");
    case ScopeOverlap::BothProtected: return Dialog::tr("Both protect");
    case ScopeOverlap::Protected: return Dialog::tr("Edit and protect");
    case ScopeOverlap::ReviewOnly: return Dialog::tr("Review only");
    case ScopeOverlap::Unspecified: return Dialog::tr("Scope unspecified");
    }
    return {};
}

struct ScopeReview : QDialog {
    HandoffTeam team;
    const HandoffHistory& history;
    QList<AssignmentConflict> issues;
    QTreeWidget* rows = new QTreeWidget;
    QComboBox* options = new QComboBox;
    QPlainTextEdit* preview = new QPlainTextEdit;
    QPushButton* apply = new QPushButton(tr("Apply to plan preview"));
    QPushButton* save = nullptr;

    ScopeReview(QWidget* parent, const HandoffTeam& work, const HandoffHistory& receipts, int initial);
    int index() const { return rows->indexOfTopLevelItem(rows->currentItem()); }
    void choose();
    void updatePreview();
    void updateRow(int row);
    QStringList details(const HandoffTeam& candidate, int part, const QStringList& rules) const;
};

ScopeReview::ScopeReview(QWidget* parent, const HandoffTeam& work, const HandoffHistory& receipts, int initial)
    : QDialog(parent), team(work), history(receipts), issues(reviewAssignments(team)) {
    setWindowTitle(tr("Review scopes…"));
    resize(650, 510);
    auto* layout = new QVBoxLayout(this);
    rows->setObjectName("scopeIssues");
    rows->setHeaderLabels({tr("Path"), tr("Parts"), tr("Overlap"), tr("Agreement")});
    rows->setRootIsDecorated(false);
    layout->addWidget(rows, 1);
    options->setObjectName("scopeAction");
    options->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    layout->addWidget(options);
    preview->setObjectName("scopePreview");
    preview->setReadOnly(true);
    layout->addWidget(preview, 2);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    save = buttons->button(QDialogButtonBox::Save);
    apply->setObjectName("scopeApply");
    buttons->addButton(apply, QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    for (int i = 0; i < issues.size(); ++i) {
        new QTreeWidgetItem(rows);
        updateRow(i);
    }
    connect(rows, &QTreeWidget::currentItemChanged, this, &ScopeReview::choose);
    connect(options, &QComboBox::currentIndexChanged, this, &ScopeReview::updatePreview);
    connect(apply, &QPushButton::clicked, this, [this] {
        if (team.agree(issues.at(index()), static_cast<ScopeChoice>(options->currentData().toInt()))) {
            updateRow(index());
            choose();
        }
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    rows->setCurrentItem(rows->topLevelItem(initial >= 0 && initial < issues.size() ? initial : 0));
    choose();
}

void ScopeReview::updateRow(int row) {
    const auto& issue = issues.at(row);
    auto* entry = rows->topLevelItem(row);
    entry->setText(0, issue.path);
    entry->setText(1, team.parts.at(issue.left).name + QStringLiteral(" · ") + team.parts.at(issue.right).name);
    entry->setText(2, category(issue.kind));
    for (const auto& agreement : std::as_const(team.agreements)) {
        if (agreement.issue == issue) {
            entry->setText(3, agreement.text(team));
        }
    }
}

void ScopeReview::choose() {
    const QSignalBlocker quiet(options);
    options->clear();
    options->addItem(tr("Choose how to share this path"), -1);
    if (index() >= 0) {
        const auto& issue = issues.at(index());
        for (auto choice : {ScopeChoice::LeftEdits, ScopeChoice::RightEdits, ScopeChoice::LeftFirst, ScopeChoice::RightFirst}) {
            if (issue.allows(choice)) {
                options->addItem(ScopeAgreement{issue, choice}.text(team), static_cast<int>(choice));
            }
        }
    }
    options->setEnabled(options->count() > 1);
    updatePreview();
}

QStringList ScopeReview::details(const HandoffTeam& candidate, int part, const QStringList& rules) const {
    const auto& value = candidate.parts.at(part);
    QStringList lines{value.name, rules.isEmpty() ? tr("Scope unspecified") : rules.join(QStringLiteral(" · "))};
    if (const auto* receipt = history.find(value.receipt)) {
        lines << tr("Pasted scope #%1").arg(value.receipt) << receipt->scope;
        if (candidate.scopePending(part)) {
            lines << tr("Prepare a separate scope update in the work plan.");
        } else if (value.scopeDelivery) {
            lines << tr("Agreement pasted as #%1").arg(value.scopeDelivery);
        }
    } else {
        lines << tr("Draft preview") << candidate.draft(part).scope();
    }
    lines << candidate.scopeNotes(part);
    return lines;
}

void ScopeReview::updatePreview() {
    save->setEnabled(options->currentIndex() <= 0);
    apply->setEnabled(false);
    if (index() < 0) {
        preview->setPlainText(tr("No shared paths"));
        return;
    }
    const auto& issue = issues.at(index());
    auto candidate = team;
    QStringList lines{category(issue.kind)};
    if (options->currentIndex() > 0) {
        const auto choice = static_cast<ScopeChoice>(options->currentData().toInt());
        if (candidate.agree(issue, choice)) {
            apply->setEnabled(true);
            lines << tr("Confirmations and reviews for these parts and their dependents will need rechecking.");
        } else {
            lines << tr("Check for a dependency cycle or a conflicting review-only agreement.");
        }
    }
    lines << QString() << details(candidate, issue.left, issue.leftRules);
    lines << QString() << details(candidate, issue.right, issue.rightRules);
    preview->setPlainText(lines.join(u'\n'));
}

}  // namespace

bool editAssignmentScopes(QWidget* parent, HandoffTeam& team, const HandoffHistory& history, int initial) {
    ScopeReview dialog(parent, team, history, initial);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    team = std::move(dialog.team);
    return true;
}

}  // namespace je
