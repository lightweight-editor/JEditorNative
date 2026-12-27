#include "ui/AgentHandoffDialog.h"

#include "core/ReviewComments.h"
#include "ui/TestsPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace je {

namespace {

using Dialog = AgentHandoffDialog;

QString stateLabel(ReviewState state) {
    switch (state) {
    case ReviewState::Waiting: return Dialog::tr("Waiting for two reviews");
    case ReviewState::DifferentVersions: return Dialog::tr("Different versions");
    case ReviewState::Disagree: return Dialog::tr("Opinions differ");
    case ReviewState::Same: return Dialog::tr("Opinions match");
    case ReviewState::Missing: return Dialog::tr("Source expired");
    }
    return {};
}

struct Opinions : QDialog {
    HandoffTeam work;
    const HandoffHistory& history;
    const QString tree;
    QComboBox* criteria = new QComboBox;
    QCheckBox* conflicts = new QCheckBox(tr("Only disagreements"));
    QComboBox* reviewers = new QComboBox;
    QComboBox* versions = new QComboBox;
    QComboBox* answer = new QComboBox;
    QComboBox* evidence = new QComboBox;
    QLineEdit* note = new QLineEdit;
    QPlainTextEdit* report = new QPlainTextEdit;
    QPushButton* save = new QPushButton(tr("Record opinion"));
    QComboBox* decision = new QComboBox;
    QLineEdit* reason = new QLineEdit;
    QPushButton* decide = new QPushButton(tr("Record decision"));
    Opinions(QWidget* parent, const HandoffTeam& team, const HandoffHistory& receipts, const QString& version);
    void populate();
    void choose();
    void load();
    void refresh();
    void connectInputs();
    int row() const { return criteria->currentIndex() < 0 ? -1 : criteria->currentData().toInt(); }
};

Opinions::Opinions(QWidget* parent, const HandoffTeam& team, const HandoffHistory& receipts, const QString& version)
    : QDialog(parent), work(team), history(receipts), tree(version) {
    setWindowTitle(tr("Compare opinions…"));
    resize(780, 580);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(conflicts);
    criteria->setObjectName("teamCriteria");
    criteria->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    layout->addWidget(criteria);
    report->setReadOnly(true);
    report->setObjectName("teamOpinions");
    layout->addWidget(report, 1);
    auto* form = new QFormLayout;
    form->addRow(tr("Reviewer"), reviewers);
    form->addRow(tr("Version reviewed"), versions);
    answer->addItems({tr("Waiting for reply"), tr("Agree"), tr("Needs changes"), tr("Insufficient evidence")});
    form->addRow(tr("Opinion"), answer);
    form->addRow(tr("Evidence"), evidence);
    form->addRow(note, save);
    decision->addItems({tr("Adopt"), tr("Return to agent"), tr("Check later")});
    form->addRow(tr("Your decision"), decision);
    reason->setPlaceholderText(tr("Why?"));
    form->addRow(reason, decide);
    layout->addLayout(form);
    for (auto* box : {reviewers, versions, evidence}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connectInputs();
    populate();
}

void Opinions::connectInputs() {
    connect(criteria, &QComboBox::currentIndexChanged, this, &Opinions::choose);
    connect(conflicts, &QCheckBox::toggled, this, &Opinions::populate);
    connect(reviewers, &QComboBox::currentIndexChanged, this, &Opinions::load);
    connect(reason, &QLineEdit::textChanged, this, &Opinions::refresh);
    connect(save, &QPushButton::clicked, this, [this] {
        work.vote(reviewers->currentData().toInt(), row(), static_cast<Opinion>(answer->currentIndex()),
                  versions->currentText(), note->text(), evidence->currentData().toString());
        if (conflicts->isChecked()) {
            populate();
        } else {
            refresh();
        }
    });
    connect(decide, &QPushButton::clicked, this, [this] {
        if (work.resolve(row(), static_cast<Resolution>(decision->currentIndex()), tree, reason->text(), history)) {
            reason->clear();
            refresh();
        }
    });
}

void Opinions::populate() {
    const QSignalBlocker block(criteria);
    criteria->clear();
    for (int i = 0; i < work.source.items.size(); ++i) {
        const auto& item = work.source.items.at(i);
        if (item.kind == HandoffItem::Kind::Criterion && (!conflicts->isChecked() ||
            work.consensus(i, tree, history) == ReviewState::Disagree)) {
            criteria->addItem(item.body, i);
        }
    }
    choose();
}

void Opinions::choose() {
    const QSignalBlocker block(reviewers);
    reviewers->clear();
    for (const int index : work.owners(row())) {
        const auto& part = work.parts.at(index);
        if (part.role == PartRole::Review) {
            reviewers->addItem(part.name, index);
        }
    }
    reason->clear();
    load();
}

void Opinions::load() {
    versions->clear();
    save->setEnabled(false);
    note->clear();
    answer->setCurrentIndex(0);
    evidence->setCurrentIndex(0);
    if (reviewers->currentIndex() >= 0) {
        const auto& part = work.parts.at(reviewers->currentData().toInt());
        const auto vote = part.votes.value(row());
        const auto* receipt = history.find(part.receipt);
        if (receipt) {
            for (const auto& version : {tree, receipt->inspected.tree, receipt->confirmedTree}) {
                if (!version.isEmpty() && versions->findText(version) < 0) {
                    versions->addItem(version);
                }
            }
            versions->setCurrentText(vote.tree);
            answer->setCurrentIndex(static_cast<int>(vote.opinion));
            note->setText(vote.note);
            evidence->setCurrentIndex(qMax(0, evidence->findData(vote.evidence)));
            save->setEnabled(versions->count() > 0);
        }
    }
    refresh();
}

void Opinions::refresh() {
    const auto state = work.consensus(row(), tree, history);
    QStringList lines{stateLabel(state), tr("Saved version: %1").arg(tree)};
    for (const int i : work.owners(row())) {
        const auto& part = work.parts.at(i);
        if (part.role == PartRole::Review) {
            const auto vote = part.votes.value(row());
            const auto* entry = history.find(part.receipt);
            const auto terminal = entry ? entry->terminal : tr("Not available");
            lines << QStringLiteral("%1 · #%2 · %3 · %4\n%5 · %6\n%7").arg(part.name).arg(part.receipt)
                         .arg(terminal, vote.tree, answer->itemText(static_cast<int>(vote.opinion)), vote.evidence, vote.note);
        }
    }
    const auto log = work.decisions.value(row());
    if (!log.isEmpty() && log.last().choice == Resolution::Adopt && !work.resolved(row(), tree, history)) {
        lines << tr("Evidence changed. Check acceptance again.");
    }
    for (auto it = log.crbegin(); it != log.crend(); ++it) {
        lines << QStringLiteral("%1 · %2 · %3\n%4").arg(it->time.toString(Qt::ISODate), it->tree,
                                                       decision->itemText(static_cast<int>(it->choice)), it->reason);
    }
    report->setPlainText(lines.join(QStringLiteral("\n\n")));
    decide->setEnabled(!tree.isEmpty() && !reason->text().trimmed().isEmpty() &&
                       (state == ReviewState::Same || state == ReviewState::Disagree));
}

}  // namespace

void AgentHandoffDialog::opinions() {
    compareExcerpt({});
}

void AgentHandoffDialog::compareExcerpt(const QString& excerpt) {
    showOpinions(excerpt, -1);
}

void AgentHandoffDialog::showOpinions(const QString& excerpt, int row) {
    if (team_.parts.isEmpty() || activePart_ >= 0) {
        notice_ = tr("Prepare and paste two review parts for one criterion first.");
        updatePreview();
        return;
    }
    sampleTeam([this, excerpt, row](const QString& tree, bool) {
        Opinions dialog(this, team_, history_, tree);
        if (const int found = dialog.criteria->findData(row); found >= 0) {
            dialog.criteria->setCurrentIndex(found);
        }
        if (!excerpt.isEmpty()) {
            auto* claim = new QPlainTextEdit(excerpt, &dialog);
            claim->setReadOnly(true);
            claim->setPlaceholderText(tr("External claim only"));
            auto* layout = qobject_cast<QVBoxLayout*>(dialog.layout());
            layout->insertWidget(0, new QLabel(tr("External claim only")));
            layout->insertWidget(1, claim);
        }
        dialog.evidence->addItem(tr("No link"));
        for (const auto& comment : comments_->comments()) {
            const auto text = QStringLiteral("#%1 %2").arg(comment.id).arg(commentPlace(comment));
            dialog.evidence->addItem(text, text);
        }
        QStringList ids;
        for (const auto& part : std::as_const(team_.parts)) {
            ids.append(tests_->handoffTargets(part.testKey()));
        }
        ids.removeDuplicates();
        for (const auto& id : ids) {
            dialog.evidence->addItem(id, id);
        }
        dialog.load();
        connect(this, &QDialog::finished, &dialog, &QDialog::reject);
        const auto revision = team_.revision();
        if (dialog.exec() == QDialog::Accepted && revision == team_.revision()) {
            team_ = std::move(dialog.work);
            emit receiptsChanged();
        }
    });
}

}  // namespace je
