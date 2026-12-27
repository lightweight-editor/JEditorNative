#include "ui/HandoffReplies.h"

#include "ui/AgentHandoffDialog.h"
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
    const auto left = column(columns, "sequenceClaimA", tr("External"));
    const auto right = column(columns, "sequenceClaimB", tr("External"));
    const auto local = column(columns, "sequenceLocal", tr("Local"));
    for (const auto& other : std::as_const(lines_)) {
        if (other.original.id != id || other.sheet.isEmpty()) continue;
        const auto title = other.sheet + QStringLiteral(" · ") + QString::fromLatin1(other.claim.ref.digest.toHex().left(12));
        for (auto* combo : {left.choices, right.choices}) combo->addItem(title, description(other));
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
    auto* bar = new QHBoxLayout;
    layout->addLayout(bar);
    auto* step = new QSpinBox;
    step->setObjectName("sequenceQuestionStep");
    step->setRange(1, SequencePlan::kLimit);
    bar->addWidget(new QLabel(tr("Step")));
    bar->addWidget(step);
    auto* ask = new QComboBox;
    ask->addItems({tr("Check the prerequisite state"), tr("Check whether the case was skipped")});
    bar->addWidget(ask, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    layout->addWidget(buttons);
    auto* question = buttons->addButton(tr("Prepare question"), QDialogButtonBox::ActionRole);
    question->setObjectName("sequenceAsk");
    question->setEnabled(question_->isEnabled() && left.choices->count());
    auto* start = buttons->addButton(tr("Prepare trial"), QDialogButtonBox::ActionRole);
    start->setObjectName("sequenceReplyTrial");
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(question, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(start, &QPushButton::clicked, &dialog, [&, this] {
        if (source_.package && runs->prepare(&dialog, *source_.package, id)) dialog.reject();
    });
    QObject::connect(runs, &SequenceRuns::projectReset, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted && current().original.id == id) {
        const auto recipient = ask->currentIndex() && right.choices->count() > 1 ? right.choices : left.choices;
        followStep(id, step->value(), !ask->currentIndex(), recipient->currentText());
    }
}

void HandoffReplies::followStep(const QString& id, int step, bool setup, const QString& recipient) {
    if (!question_->isEnabled() || !source_.package || !list_.next.id.isEmpty()) return;
    if (list_.pending.contains(id) && QMessageBox::question(window_, tr("Prepare question"),
        tr("Replace the pending question for this criterion?"), QMessageBox::Yes | QMessageBox::Cancel,
        QMessageBox::Cancel) != QMessageBox::Yes) return;
    const auto text = setup ? tr("Step %1 · Which state did earlier steps leave behind?").arg(step)
                            : tr("Step %1 · Did this case run or was it skipped?").arg(step);
    list_.pending[id] = recipient + QStringLiteral(" · ") + text;
    question_->setText(list_.pending.value(id));
    question_->setFocus();
    dirty_ = true;
    ++revision_;
}

}  // namespace je
