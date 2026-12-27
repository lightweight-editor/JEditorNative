#include "ui/SequenceCheckDialog.h"

#include "ui/SequenceRuns.h"
#include "ui/TestsPanel.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <utility>

namespace je {
namespace {

constexpr int kWidth = 800;
constexpr int kHeight = 560;

class Orders final : public QDialog {
public:
    Orders(QDialog* parent, SequenceRuns* runs, const QList<SequenceRule>& rules, const QString& tree, int suggestion, int previous);
    QList<SequenceRule> rules;
    int selectedTrial = 0;

private:
    QComboBox* field(QFormLayout* form, const QString& name, const QString& title);
    void rebuild(int index);
    void select(int index);
    void updateRule();
    void render();
    void confirm();

    SequenceRuns* runs_;
    QString tree_;
    QListWidget* items_ = new QListWidget;
    QCheckBox* required_ = new QCheckBox(tr("Required order"));
    QComboBox* before_;
    QComboBox* after_;
    QComboBox* control_;
    QPlainTextEdit* details_ = new QPlainTextEdit;
    QPushButton* confirm_;
    QPushButton* open_;
    QPushButton* remove_;
    QPushButton* add_;
    QPushButton* save_;
};

Orders::Orders(QDialog* parent, SequenceRuns* runs, const QList<SequenceRule>& saved, const QString& tree, int suggestion, int previous)
    : QDialog(parent), rules(saved), runs_(runs), tree_(tree) {
    setWindowTitle(tr("Order requirements…"));
    setObjectName("orderRequirements");
    resize(scaled(kWidth), scaled(kHeight));
    auto* layout = new QVBoxLayout(this);
    items_->setObjectName("requiredOrders");
    layout->addWidget(items_, 1);
    auto* actions = new QDialogButtonBox;
    layout->addWidget(actions);
    add_ = actions->addButton(tr("Add order"), QDialogButtonBox::ActionRole);
    remove_ = actions->addButton(tr("Remove"), QDialogButtonBox::ActionRole);
    open_ = actions->addButton(tr("Open in Tests"), QDialogButtonBox::ActionRole);
    connect(add_, &QPushButton::clicked, this, [this, suggestion, previous] {
        SequenceRule rule;
        rule.previous = previous;
        if (rules.isEmpty()) rule.before = suggestion;
        rules.append(rule);
        rebuild(static_cast<int>(rules.size()) - 1);
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        const int index = items_->currentRow();
        if (index < 0) return;
        rules.removeAt(index);
        rebuild(qMin(index, static_cast<int>(rules.size()) - 1));
    });
    connect(open_, &QPushButton::clicked, this, [this] { selectedTrial = before_->currentData().toInt(); accept(); });
    auto* form = new QFormLayout;
    layout->addLayout(form);
    before_ = field(form, "orderBefore", tr("Before the fix"));
    after_ = field(form, "orderAfter", tr("After the fix"));
    control_ = field(form, "orderControl", tr("Target first"));
    form->addRow(required_);
    details_->setObjectName("orderEvidence");
    details_->setReadOnly(true);
    layout->addWidget(details_, 2);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    save_ = buttons->button(QDialogButtonBox::Save);
    save_->setObjectName("orderSave");
    confirm_ = buttons->addButton(tr("Confirm changes…"), QDialogButtonBox::ActionRole);
    confirm_->setObjectName("orderConfirm");
    connect(confirm_, &QPushButton::clicked, this, &Orders::confirm);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(parent, &QDialog::finished, this, &QDialog::reject);
    connect(items_, &QListWidget::currentRowChanged, this, &Orders::select);
    connect(required_, &QCheckBox::clicked, this, &Orders::updateRule);
    if (rules.isEmpty() && suggestion) rules.emplaceBack().before = suggestion;
    for (auto& rule : rules) rule.previous = qMax(previous, rule.previous);
    rebuild(0);
}

QComboBox* Orders::field(QFormLayout* form, const QString& name, const QString& title) {
    auto* choices = new QComboBox;
    choices->setObjectName(name);
    choices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choices->addItem(tr("Not selected"), 0);
    for (const auto& entry : runs_->history()) {
        const auto& trial = entry.trial;
        QString label = QStringLiteral("#%1 · %2 · %3").arg(trial.session).arg(entry.title, trialStatusText(trial.status()));
        if (trial.variant) label += QStringLiteral(" · ") + tr("Local variant");
        choices->addItem(label, trial.session);
    }
    form->addRow(title, choices);
    connect(choices, &QComboBox::activated, this, &Orders::updateRule);
    return choices;
}

void Orders::rebuild(int index) {
    const QSignalBlocker block(items_);
    items_->clear();
    for (const auto& rule : std::as_const(rules)) {
        items_->addItem(QStringLiteral("#%1 → #%2").arg(rule.before).arg(rule.after));
    }
    items_->setCurrentRow(index);
    select(items_->currentRow());
}

void Orders::select(int index) {
    const auto rule = rules.value(index);
    auto set = [index](QComboBox* field, int session) {
        if (field->findData(session) < 0) field->addItem(QStringLiteral("#%1 · ").arg(session) + tr("Source expired"), session);
        field->setCurrentIndex(field->findData(session));
        field->setEnabled(index >= 0);
    };
    set(before_, rule.before);
    set(after_, rule.after);
    set(control_, rule.control);
    required_->setEnabled(index >= 0);
    required_->setChecked(rule.required);
    remove_->setEnabled(index >= 0);
    add_->setEnabled(rules.size() < runs_->history().size());
    render();
}

void Orders::updateRule() {
    const int index = items_->currentRow();
    if (index < 0) return;
    auto& rule = rules[index];
    rule.before = before_->currentData().toInt();
    rule.after = after_->currentData().toInt();
    rule.control = control_->currentData().toInt();
    rule.required = required_->isChecked();
    rule.reviewed.clear();
    render();
}

void Orders::render() {
    const int index = items_->currentRow();
    const auto rule = rules.value(index);
    const auto review = runs_->review(rule, tree_);
    QSet<int> unique;
    for (const auto& other : std::as_const(rules)) unique.insert(other.before);
    save_->setEnabled(!unique.contains(0) && unique.size() == rules.size());
    confirm_->setEnabled(index >= 0 && !review.confirmation.isEmpty() && rule.reviewed != review.confirmation);
    open_->setEnabled(save_->isEnabled() && runs_->available(runs_->sample(rule.before)));
    if (index < 0) return details_->setPlainText(tr("Add a trial to require its execution order."));
    const QString summary = QStringLiteral("#%1 → #%2 · ").arg(rule.before).arg(rule.after)
        + (rule.required ? tr("Required order") : tr("Reference only"));
    items_->item(index)->setText(summary);
    auto lines = review.details;
    for (int id : {rule.before, rule.after, rule.control}) {
        if (!id) continue;
        const auto sample = runs_->sample(id);
        if (!sample.trial.session) continue;
        lines << QStringLiteral("#%1 · %2").arg(id).arg(sample.title);
        if (sample.link.present()) lines << tr("Original") << sample.link.requested.nodes.join(QStringLiteral(" → "));
        lines << tr("Requested") << sample.trial.plan.nodes.join(QStringLiteral(" → "));
        lines << tr("Observed") << sample.trial.sequence.actual().join(QStringLiteral(" → "));
    }
    if (!save_->isEnabled()) lines.prepend(tr("Choose a different baseline for each order."));
    details_->setPlainText(lines.join(u'\n'));
}

void Orders::confirm() {
    const int index = items_->currentRow();
    if (index < 0) return;
    const auto review = runs_->review(rules.at(index), tree_);
    if (review.confirmation.isEmpty()) return;
    QMessageBox box(QMessageBox::Question, tr("Confirm changes…"), tr("Keep this result after reviewing the changes?"),
                    QMessageBox::Yes | QMessageBox::Cancel, this);
    box.setDefaultButton(QMessageBox::Cancel);
    box.setTextFormat(Qt::PlainText);
    box.setDetailedText(details_->toPlainText());
    connect(this, &QDialog::finished, &box, &QDialog::reject);
    if (box.exec() != QMessageBox::Yes) return;
    if (review.confirmation == runs_->review(rules.at(index), tree_).confirmation) rules[index].reviewed = review.confirmation;
    render();
}

}  // namespace

bool reviewOrders(QDialog* parent, SequenceRuns* runs, QList<SequenceRule>& rules, const QString& tree, int suggestion,
                  int& trial, int previous) {
    Orders dialog(parent, runs, rules, tree, suggestion, previous);
    if (dialog.exec() != QDialog::Accepted) return false;
    rules = dialog.rules;
    trial = dialog.selectedTrial;
    return true;
}

}  // namespace je
