#include "ui/AgentHandoffDialog.h"

#include "ui/HandoffTransfer.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace je {

bool AgentHandoffDialog::canCloseTransfer() {
    const auto links = linkSummary(true);
    if (!links.isEmpty()) {
        QMessageBox question(QMessageBox::Question, tr("Work plan…"), tr("Close this project and release these local links?"),
                             QMessageBox::Yes | QMessageBox::Cancel, this);
        question.setObjectName("handoffRelease");
        question.setTextFormat(Qt::PlainText);
        question.setInformativeText(links);
        question.setDefaultButton(QMessageBox::Cancel);
        if (question.exec() != QMessageBox::Yes) {
            return false;
        }
    }
    return !transfer_ || transfer_->canClose();
}

bool AgentHandoffDialog::prepareReturn(HandoffDraft draft, std::function<QString()> changed, std::function<void(int)> pastedCallback,
                                       std::function<QString()> checkFiles) {
    if (!draft_.empty() || draft.empty() || activePart_ >= 0 || !form_->isEnabled() || project_ != queue_->project()) {
        return false;
    }
    draft_ = std::move(draft);
    replyGuard_ = std::move(changed);
    onDelivery_ = std::move(pastedCallback);
    verifyFiles_ = std::move(checkFiles);
    activeVersion_.clear();
    edit();
    sampleTeam([this](const QString& tree, bool) {
        activeVersion_ = tree;
        if (tree.isEmpty()) {
            notice_ = tr("Save changes and prepare the reply again.");
        }
        updatePreview();
    });
    return true;
}

namespace {

constexpr int kMaxQuestions = 100;
constexpr int kTextLimit = 2048;

struct QuestionEditor : QDialog {
    QLineEdit* text = new QLineEdit;
    QLineEdit* answer = new QLineEdit;
    QListWidget* rows = new QListWidget;
    QComboBox* recipient = new QComboBox;
    QCheckBox* criterion = new QCheckBox(tr("Add the answer as a new acceptance criterion"));
    QPlainTextEdit* preview = new QPlainTextEdit;
    QPushButton* prepare = nullptr;
    bool sending = false;

    QuestionEditor(QWidget* parent, const Clarification& original, const HandoffTeam& team);
    void showPreview();
    Clarification resultFor(Clarification item) const;
};

QuestionEditor::QuestionEditor(QWidget* parent, const Clarification& original, const HandoffTeam& team) : QDialog(parent) {
    setWindowTitle(tr("Questions…"));
    resize(650, 530);
    auto* column = new QVBoxLayout(this);
    auto* source = new QLabel(original.source);
    source->setTextFormat(Qt::PlainText);
    source->setWordWrap(true);
    source->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    column->addWidget(source);
    text->setObjectName("clarificationText");
    answer->setObjectName("clarificationAnswer");
    text->setMaxLength(kTextLimit);
    answer->setMaxLength(kTextLimit);
    text->setPlaceholderText(tr("What needs clarification?"));
    answer->setPlaceholderText(tr("Your answer"));
    text->setText(original.question);
    answer->setText(original.answer);
    column->addWidget(text);
    column->addWidget(answer);
    column->addWidget(new QLabel(tr("Affected items")));
    rows->setObjectName("clarificationRows");
    for (int i = 0; i < team.source.items.size(); ++i) {
        const auto& item = team.source.items.at(i);
        auto* row = new QListWidgetItem(item.kind == HandoffItem::Kind::Criterion ? item.body : item.title, rows);
        row->setCheckState(original.rows.contains(i) ? Qt::Checked : Qt::Unchecked);
    }
    column->addWidget(rows);
    column->addWidget(criterion);
    column->addWidget(preview);
    preview->setReadOnly(true);
    recipient->addItem(tr("Choose a terminal in the draft"), -1);
    for (int i = 0; i < team.parts.size(); ++i) {
        const auto& part = team.parts.at(i);
        if (part.role == PartRole::Self) {
            continue;
        }
        const auto record = original.delivery.value(i);
        QString state = record.receipt ? tr("Revision %1 · #%2").arg(record.revision).arg(record.receipt) : tr("Not yet pasted");
        if (record.receipt && original.waiting(i, part.receipt)) {
            state += QStringLiteral(" · ") + tr("Needs update");
        }
        recipient->addItem(part.name + QStringLiteral(" · ") + state, i);
    }
    column->addWidget(recipient);
    auto* actions = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    column->addWidget(actions);
    prepare = actions->addButton(tr("Prepare reply…"), QDialogButtonBox::ActionRole);
    prepare->setObjectName("clarificationPrepare");
    connect(prepare, &QPushButton::clicked, this, [this] { sending = true; accept(); });
    connect(actions, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(actions, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(text, &QLineEdit::textChanged, this, &QuestionEditor::showPreview);
    connect(answer, &QLineEdit::textChanged, this, &QuestionEditor::showPreview);
    connect(rows, &QListWidget::itemChanged, this, &QuestionEditor::showPreview);
    showPreview();
}

void QuestionEditor::showPreview() {
    QStringList lines;
    for (int i = 0; i < rows->count(); ++i) {
        if (rows->item(i)->checkState() == Qt::Checked) {
            lines << rows->item(i)->text();
        }
    }
    lines << text->text() << answer->text();
    preview->setPlainText(lines.join(u'\n'));
    const bool valid = !text->text().trimmed().isEmpty();
    findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->setEnabled(valid);
    prepare->setEnabled(valid);
    criterion->setEnabled(!answer->text().trimmed().isEmpty());
}

Clarification QuestionEditor::resultFor(Clarification item) const {
    QSet<int> selected;
    for (int i = 0; i < rows->count(); ++i) {
        if (rows->item(i)->checkState() == Qt::Checked) {
            selected.insert(i);
        }
    }
    item.revise(text->text().trimmed(), answer->text().trimmed(), selected);
    return item;
}

int selectQuestion(QWidget* parent, const QList<Clarification>& questions, const QString& source, const QString& question) {
    if (!question.isEmpty() || questions.isEmpty()) {
        for (int i = 0; i < questions.size(); ++i) {
            if (questions.at(i).source == source && questions.at(i).question == question) {
                return i;
            }
        }
        return static_cast<int>(questions.size());
    }
    QMenu menu(parent);
    if (questions.size() < kMaxQuestions) {
        menu.addAction(QDialog::tr("New question…"))->setData(questions.size());
    }
    for (int i = 0; i < questions.size(); ++i) {
        const auto& item = questions.at(i);
        const auto title = QStringLiteral("%1 · %2").arg(item.revision).arg(item.question.left(80));
        menu.addAction(QString(title).replace(u'&', QStringLiteral("&&")))->setData(i);
    }
    const auto* selected = menu.exec(QCursor::pos());
    return selected ? selected->data().toInt() : -1;
}

}  // namespace

void AgentHandoffDialog::clarify(const QString& source, const QString& question) {
    const int index = selectQuestion(this, team_.questions, source, question);
    editQuestion(index, source, question);
}

void AgentHandoffDialog::editQuestion(int index, const QString& source, const QString& question) {
    if (index < 0 || index > team_.questions.size() || index >= kMaxQuestions) {
        return;
    }
    const bool adding = index == team_.questions.size();
    auto original = adding ? Clarification{.source = source} : team_.questions.at(index);
    if (adding) {
        original.revise(question, {}, {});
    }
    QuestionEditor dialog(this, original, team_);
    if (replyGuard_ || activePart_ >= 0 || gapsUnchanged_) {
        dialog.criterion->hide();
    }
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    const auto revision = team_.revision();
    if (dialog.exec() != QDialog::Accepted || team_.revision() != revision) {
        return;
    }
    const auto updated = dialog.resultFor(original);
    if (adding || updated.revision != original.revision || dialog.criterion->isChecked()) {
        team_.changed();
    }
    if (adding) {
        team_.questions.append(updated);
    } else {
        team_.questions[index] = updated;
    }
    if (dialog.criterion->isChecked() && !updated.answer.isEmpty() && !replyGuard_ && activePart_ < 0) {
        HandoffItem item{HandoffItem::Kind::Criterion, tr("Acceptance criterion"), updated.answer};
        if (team_.source.empty() && !dialog.sending) {
            draft_.items.append(item);
            populate();
        } else if (!team_.source.empty()) {
            team_.source.items.append(item);
        }
    }
    emit receiptsChanged();
    if (dialog.sending) {
        prepareAnswer(index, dialog.recipient->currentData().toInt(), dialog.criterion->isChecked());
    }
}

void AgentHandoffDialog::prepareAnswer(int question, int part, bool criterion) {
    const auto& item = team_.questions.at(question);
    const int assignment = part < 0 ? 0 : team_.parts.at(part).receipt;
    HandoffDraft draft;
    draft.goal = part < 0 ? tr("Clarification") : tr("Clarification for %1").arg(team_.parts.at(part).name);
    const auto kind = criterion && !item.answer.isEmpty() ? HandoffItem::Kind::Criterion : HandoffItem::Kind::Verification;
    HandoffItem message{kind, item.question, item.answer};
    message.external = !item.source.isEmpty();
    draft.items.append(message);
    const auto guard = [this, question, part, assignment, revision = item.revision] {
        if (question >= team_.questions.size() || team_.questions.at(question).revision != revision ||
            (part >= 0 && (part >= team_.parts.size() || team_.parts.at(part).receipt != assignment))) {
            return tr("Evidence changed. Check acceptance again.");
        }
        if (assignment && recipient_->currentIndex() >= 0) {
            const auto* receipt = history_.find(assignment);
            const auto& target = targets_.at(recipient_->currentIndex());
            if (!receipt || target.terminal != receipt->terminal || target.id != receipt->agentId) {
                return tr("Choose the original recipient for this part.");
            }
        }
        return QString();
    };
    if (!prepareReturn(std::move(draft), guard, [this, question, part, assignment](int number) {
            team_.questions[question].delivered(part, assignment, number);
            team_.changed();
            emit receiptsChanged();
        })) {
        notice_ = tr("Clear the draft to prepare a different part.");
        updatePreview();
    }
}

}  // namespace je
