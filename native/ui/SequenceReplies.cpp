#include "ui/HandoffReplies.h"

#include "ui/AgentHandoffDialog.h"
#include "ui/HandoffTransfer.h"
#include "ui/SequenceRuns.h"
#include "ui/TestsPanel.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <utility>

namespace je {

QList<int> SequenceRuns::observations(const SourceRef& source, const QString& criterion) const {
    QList<int> matches;
    for (const auto& item : history_) {
        if (item.link.present() && item.link.source == source && item.link.criterion == criterion && available(item))
            matches.append(item.trial.session);
    }
    return matches;
}

QString SequenceRuns::observation(int session) const {
    const auto item = sample(session);
    if (!available(item) || !item.link.present()) return {};
    const SequenceTrial* baseline = nullptr;
    for (const auto& earlier : history_) {
        if (earlier.trial.session >= session || !available(earlier) || earlier.link.attachment != item.link.attachment
            || !earlier.trial.comparable(item.trial) || !earlier.trial.sameFailure(earlier.trial)) continue;
        baseline = &earlier.trial;
        break;
    }
    return sequenceObservation(item.link, item.trial, baseline);
}

namespace {

struct TrialColumn {
    QComboBox* choices;
    QPlainTextEdit* text;
};

TrialColumn column(QBoxLayout* parent, const QString& name, const QString& title) {
    auto* layout = new QVBoxLayout;
    parent->addLayout(layout, 1);
    layout->addWidget(new QLabel(title));
    auto* choices = new QComboBox;
    choices->setObjectName(name);
    choices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    layout->addWidget(choices);
    auto* view = new QPlainTextEdit;
    view->setObjectName(name + "Text");
    view->setReadOnly(true);
    layout->addWidget(view);
    QObject::connect(choices, &QComboBox::currentIndexChanged, view, [=] { view->setPlainText(choices->currentData().toString()); });
    return {choices, view};
}

struct QuestionFields {
    QComboBox* side = new QComboBox;
    QSpinBox* step = new QSpinBox;
    QComboBox* ask = new QComboBox;

    QuestionFields(QVBoxLayout* layout, bool paired) {
        auto* bar = new QHBoxLayout;
        layout->addLayout(bar);
        side->setObjectName("sequenceReplySide");
        side->addItem(HandoffReplies::tr("Reply") + QStringLiteral(" A"));
        if (paired) side->addItem(HandoffReplies::tr("Reply") + QStringLiteral(" B"));
        bar->addWidget(side);
        step->setObjectName("sequenceQuestionStep");
        step->setRange(1, SequencePlan::kLimit);
        bar->addWidget(new QLabel(HandoffReplies::tr("Step")));
        bar->addWidget(step);
        ask->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        ask->addItems({HandoffReplies::tr("Check the prerequisite state"), HandoffReplies::tr("Check whether the case was skipped")});
        bar->addWidget(ask, 1);
    }
};

}  // namespace

void HandoffReplies::compareTrials() {
    const auto line = current();
    const auto id = line.original.id;
    auto* runs = owner_->tests_->sequences();
    QDialog dialog(window_);
    dialog.setWindowTitle(tr("Compare trial replies…"));
    dialog.resize(scaled(970), scaled(510));
    auto* layout = new QVBoxLayout(&dialog);
    auto* columns = new QHBoxLayout;
    layout->addLayout(columns, 1);
    const auto left = column(columns, "sequenceClaimA", tr("External") + QStringLiteral(" A"));
    const auto right = column(columns, "sequenceClaimB", tr("External") + QStringLiteral(" B"));
    const auto local = column(columns, "sequenceLocal", tr("Local"));
    for (const auto& other : std::as_const(lines_)) {
        if (other.original.id != id || other.sheet.isEmpty()) continue;
        const auto title = other.sheet + QStringLiteral(" · ") + QString::fromLatin1(other.claim.ref.digest.toHex().left(12));
        for (auto* combo : {left.choices, right.choices}) {
            combo->addItem(title, description(other));
            combo->setItemData(combo->count() - 1, other.claim.collision, Qt::UserRole + 1);
        }
        if (other.claim.ref == line.claim.ref) left.choices->setCurrentIndex(left.choices->count() - 1);
    }
    if (left.choices->count() > 1) right.choices->setCurrentIndex(left.choices->currentIndex() ? 0 : 1);
    else {
        right.choices->clear();
        right.text->setPlainText(tr("Source missing"));
    }
    for (int session : runs->observations(list_.source, id)) {
        local.choices->addItem(QStringLiteral("#%1").arg(session), runs->observation(session));
    }
    if (!local.choices->count()) local.text->setPlainText(tr("Local rerun required"));
    const QuestionFields fields(layout, right.choices->count() > 0);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    layout->addWidget(buttons);
    auto* question = buttons->addButton(tr("Prepare question"), QDialogButtonBox::ActionRole);
    question->setObjectName("sequenceAsk");
    const auto recipient = [=] { return fields.side->currentIndex() ? right.choices : left.choices; };
    const auto allowed = [=, this] {
        return question_->isEnabled() && left.choices->count() && !recipient()->currentData(Qt::UserRole + 1).toBool();
    };
    for (auto* choice : {fields.side, left.choices, right.choices}) {
        QObject::connect(choice, &QComboBox::currentIndexChanged, &dialog, [=] { question->setEnabled(allowed()); });
    }
    question->setEnabled(allowed());
    auto* start = buttons->addButton(tr("Prepare trial"), QDialogButtonBox::ActionRole);
    start->setObjectName("sequenceReplyTrial");
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(question, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(start, &QPushButton::clicked, &dialog, [&, this] {
        if (source_.package && runs->prepare(&dialog, *source_.package, id)) {
            dialog.reject();
            window_->accept();
            if (owner_->isVisible()) owner_->reject();
        }
    });
    QObject::connect(window_, &QDialog::finished, &dialog, &QDialog::reject);
    QObject::connect(owner_, &QDialog::finished, &dialog, &QDialog::reject);
    QObject::connect(runs, &SequenceRuns::projectReset, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted && transfer_->current() && current().original.id == id && allowed()) {
        followStep(id, fields.step->value(), !fields.ask->currentIndex(), recipient()->currentText());
    }
}

void HandoffReplies::followStep(const QString& id, int step, bool setup, const QString& recipient) {
    if (!question_->isEnabled() || !source_.package || !list_.next.id.isEmpty()) return;
    if (list_.pending.contains(id) && QMessageBox::question(window_, tr("Prepare question"),
        tr("Replace the pending question for this criterion?"), QMessageBox::Yes | QMessageBox::Cancel,
        QMessageBox::Cancel) != QMessageBox::Yes) return;
    if (!transfer_->current() || current().original.id != id || !question_->isEnabled()) return;
    const auto text = setup ? tr("Step %1 · Which state did earlier steps leave behind?").arg(step)
                            : tr("Step %1 · Did this case run or was it skipped?").arg(step);
    list_.pending[id] = recipient + QStringLiteral(" · ") + text;
    question_->setText(list_.pending.value(id));
    question_->setFocus();
    dirty_ = true;
    ++revision_;
}

}  // namespace je
