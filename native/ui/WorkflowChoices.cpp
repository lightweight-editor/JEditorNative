#include "ui/WorkflowChoices.h"

#include "core/WorkflowAssignments.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

QString tr(const char* source) {
    return QCoreApplication::translate("WorkflowChoices", source);
}

using Side = WorkflowChoiceSide;
using Plan = WorkflowDefinition;

class CompareVersions : public QDialog {
public:
    CompareVersions(QWidget* parent, const std::optional<Plan>& a, const Plan& b, const Plan& c)
        : QDialog(parent), base_(a), local_(b), incoming_(c) {
        setWindowTitle(tr("Compare workflow versions"));
        setObjectName("workflowCompare");
        resize(760, 560);
        auto* layout = new QVBoxLayout(this);
        layout->addWidget(workflowLabel(base_ ? tr("Choose which changes to keep. Each unresolved row needs a decision.")
                                              : tr("No shared version was found. Review every difference.")));
        rows_ = new QTreeWidget;
        rows_->setObjectName("workflowDifferences");
        rows_->setRootIsDecorated(false);
        rows_->setHeaderLabels({tr("Changed field"), tr("Keep")});
        rows_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        layout->addWidget(rows_, 2);
        text_ = workflowText("workflowSides");
        layout->addWidget(text_, 2);
        auto* row = new QHBoxLayout;
        layout->addLayout(row);
        auto* ours = workflowButton(tr("Keep mine"), "workflowKeepLocal");
        auto* theirs = workflowButton(tr("Use incoming"), "workflowKeepIncoming");
        row->addWidget(ours);
        row->addWidget(theirs);
        message_ = workflowLabel();
        layout->addWidget(message_);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        ok_ = buttons->button(QDialogButtonBox::Ok);
        layout->addWidget(buttons);
        connect(ours, &QPushButton::clicked, this, [this] { decide(Side::Local); });
        connect(theirs, &QPushButton::clicked, this, [this] { decide(Side::Incoming); });
        connect(rows_, &QTreeWidget::currentItemChanged, this, [this] { showValues(); });
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        fill();
    }

    std::optional<Plan> selected;

private:
    const std::optional<Plan>& base_;
    const Plan& local_;
    const Plan& incoming_;
    QTreeWidget* rows_;
    QPlainTextEdit* text_;
    QLabel* message_;
    QPushButton* ok_;
    QMap<QString, Side> choices_;
    QList<WorkflowDifference> changes_;

    int index() const { return rows_->indexOfTopLevelItem(rows_->currentItem()); }

    void showValues() {
        const auto i = index();
        if (i < 0 || i >= changes_.size()) return;
        const auto& diff = changes_.at(i);
        text_->setPlainText(tr("Shared version\n%1\n\nMine\n%2\n\nIncoming\n%3").arg(diff.base, diff.local, diff.incoming));
    }

    void decide(Side side) {
        const auto i = index();
        if (i < 0 || i >= changes_.size()) return;
        choices_.insert(changes_.at(i).path, side);
        fill();
    }

    void fill() {
        auto merge = mergeWorkflow(base_, local_, incoming_, choices_);
        changes_ = std::move(merge.differences);
        int first = -1;
        for (int i = 0; i < changes_.size(); ++i) {
            const auto& diff = changes_.at(i);
            const bool needed = diff.conflict && !choices_.contains(diff.path);
            if (needed && first < 0) first = i;
            auto* row = rows_->topLevelItem(i);
            if (!row) row = new QTreeWidgetItem(rows_, {diff.path});
            row->setText(1, needed ? tr("Choose") : diff.side == Side::Local ? tr("Mine") : tr("Incoming"));
        }
        if (first >= 0 || index() < 0) rows_->setCurrentItem(rows_->topLevelItem(std::max(first, 0)));
        selected = std::move(merge.plan);
        message_->setText(!merge.error.isEmpty() ? merge.error : merge.unresolved ? tr("Decisions left: %1").arg(merge.unresolved)
                          : changes_.isEmpty() ? tr("These versions are identical.") : tr("Ready to preview the merged workflow."));
        ok_->setEnabled(selected.has_value());
        showValues();
    }
};

Plan subset(const Plan& plan, QTreeWidget* tree) {
    Plan copy{.id = plan.id, .name = plan.name};
    for (int i = 0; i < plan.steps.size(); ++i) {
        const auto* row = tree->topLevelItem(i);
        if (row->checkState(0) == Qt::Unchecked) continue;
        auto step = plan.steps.at(i);
        if (auto* work = std::get_if<WorkflowHandoff>(&step.task)) {
            for (int j = row->childCount() - 1; j >= 0; --j)
                if (row->child(j)->checkState(0) == Qt::Unchecked) work->criteria.removeAt(j);
        }
        copy.steps.append(step);
    }
    for (const auto& input : plan.inputs) {
        const auto field = QStringLiteral("{{input.") + input.id + QStringLiteral("}}");
        for (const auto& step : std::as_const(copy.steps)) {
            if (!step.goal.contains(field) && (!step.handoff() ||
                std::none_of(step.handoff()->criteria.cbegin(), step.handoff()->criteria.cend(),
                             [&](const auto& item) { return item.text.contains(field); }))) continue;
            copy.inputs.append(input);
            break;
        }
    }
    return copy;
}

}  // namespace

QString workflowVersion(const QByteArray& digest) {
    constexpr int kShortDigest = 12;
    return QString::fromLatin1(digest.toHex().left(kShortDigest));
}

QLabel* workflowLabel(const QString& text) {
    auto* label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setText(text);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    return label;
}

QPushButton* workflowButton(const QString& text, const char* name) {
    auto* button = new QPushButton(text);
    button->setObjectName(QLatin1StringView(name));
    button->setAutoDefault(false);
    return button;
}

QPlainTextEdit* workflowText(const char* name) {
    auto* view = new QPlainTextEdit;
    view->setObjectName(QLatin1StringView(name));
    view->setReadOnly(true);
    view->setTabChangesFocus(true);
    view->setMinimumWidth(0);
    return view;
}

bool workflowConfirm(QWidget* parent, const QString& title, const QString& prompt, const QString& details) {
    QMessageBox dialog(QMessageBox::Question, title, {}, QMessageBox::Ok | QMessageBox::Cancel, parent);
    dialog.setTextFormat(Qt::PlainText);
    dialog.setText(prompt);
    if (!details.isEmpty()) dialog.setDetailedText(details);
    dialog.setDefaultButton(QMessageBox::Cancel);
    return dialog.exec() == QMessageBox::Ok;
}

QString workflowRole(const WorkflowStep& step) {
    if (const auto* work = step.handoff()) {
        if (work->role == PartRole::Review) return tr("Independent review");
        if (work->role == PartRole::Test) return tr("Write tests");
        return tr("Fix");
    }
    if (const auto* check = step.check()) {
        if (check->mode == WorkflowCheck::Mode::Full) return tr("Full test run");
        if (check->mode == WorkflowCheck::Mode::Ordered) return tr("Ordered tests");
        return tr("Local check");
    }
    return tr("Manual");
}

QString workflowRequirement(const WorkflowStep& step) {
    QStringList lines{step.id + QStringLiteral(" · ") + workflowRole(step), step.goal};
    if (!step.needs.isEmpty()) lines << tr("Requires: %1").arg(step.needs.join(", "));
    if (const auto* work = step.handoff()) {
        lines << tr("Scope (! protects a path): %1").arg(work->scope.join(", "));
        for (const auto& item : work->criteria) lines << QStringLiteral("• %1 · %2").arg(item.id, item.text);
    }
    if (const auto* check = step.check()) {
        lines << tr("Local binding: %1").arg(check->slot);
        for (int i = 0; i < check->order.nodes.size(); ++i)
            lines << QStringLiteral("%1%2  %3").arg(i == check->order.target ? "→ " : "   ").arg(i + 1).arg(check->order.nodes.at(i));
    }
    return lines.join('\n');
}

QString workflowOutline(const WorkflowDefinition& plan) {
    QStringList text{plan.name + QStringLiteral(" · ") + plan.id};
    for (const auto& input : plan.inputs) text << tr("Input %1 · %2").arg(input.id, input.label);
    for (const auto& step : plan.steps) text << workflowRequirement(step);
    text << tr("Final acceptance requires a person to verify all steps on the saved version.");
    return text.join(QStringLiteral("\n\n"));
}

std::optional<Plan> compareWorkflow(QWidget* parent, const std::optional<Plan>& base, const Plan& local, const Plan& incoming) {
    CompareVersions dialog(parent, base, local, incoming);
    if (dialog.exec() != QDialog::Accepted) return {};
    return dialog.selected;
}

std::optional<Plan> chooseWorkflowItems(QWidget* parent, const Plan& plan, bool sharing) {
    QDialog dialog(parent);
    dialog.setObjectName("workflowSubset");
    dialog.setWindowTitle(sharing ? tr("Preview shared template") : tr("Copy selected requirements"));
    dialog.resize(720, 540);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(workflowLabel(tr("Choose steps and criteria. Check the JSON below for private text and paths. "
                                       "Input values, recipients, local settings and results are excluded.")));
    auto* tree = new QTreeWidget;
    tree->setObjectName("workflowSelection");
    tree->setHeaderLabel(tr("Requirements"));
    for (const auto& step : plan.steps) {
        auto* row = new QTreeWidgetItem(tree, {step.id + QStringLiteral(" · ") + step.goal});
        row->setCheckState(0, Qt::Checked);
        if (!step.handoff()) continue;
        row->setFlags(row->flags() | Qt::ItemIsAutoTristate);
        for (const auto& criterion : step.handoff()->criteria) {
            auto* item = new QTreeWidgetItem(row, {criterion.text});
            item->setCheckState(0, Qt::Checked);
        }
    }
    layout->addWidget(tree, 1);
    auto* json = workflowText("workflowPortable");
    layout->addWidget(json, 1);
    auto* message = workflowLabel();
    layout->addWidget(message);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    Plan selected;
    const auto update = [&] {
        selected = subset(plan, tree);
        const auto error = workflowProblem(selected);
        message->setText(error);
        json->setPlainText(error.isEmpty() ? QString::fromUtf8(encodeWorkflow(selected)) : QString());
        buttons->button(QDialogButtonBox::Ok)->setEnabled(error.isEmpty());
    };
    QObject::connect(tree, &QTreeWidget::itemChanged, &dialog, update);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    update();
    if (dialog.exec() != QDialog::Accepted) return {};
    return selected;
}

std::optional<Plan> workflowInputs(QWidget* parent, const Plan& plan) {
    if (plan.inputs.isEmpty()) return plan;
    QDialog dialog(parent);
    dialog.setObjectName("workflowInputs");
    dialog.setWindowTitle(tr("Inputs for this run"));
    dialog.resize(560, 390);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(workflowLabel(tr("Values go into goals and criteria. Review them before handing off. "
                                       "They are never saved in the workflow or progress file.")));
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto* contents = new QWidget;
    auto* form = new QFormLayout(contents);
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    QMap<QString, QLineEdit*> edits;
    for (const auto& input : plan.inputs) {
        auto* value = new QLineEdit;
        value->setObjectName("workflowInput_" + input.id);
        value->setAccessibleName(input.label);
        auto* label = workflowLabel(input.label);
        label->setBuddy(value);
        form->addRow(label, value);
        edits.insert(input.id, value);
    }
    scroll->setWidget(contents);
    layout->addWidget(scroll);
    auto* message = workflowLabel();
    layout->addWidget(message);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    std::optional<Plan> result;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QMap<QString, QString> values;
        for (auto it = edits.cbegin(); it != edits.cend(); ++it) {
            const auto text = it.value()->text();
            if (workflowSensitive(text)) {
                message->setText(tr("Remove possible credentials before continuing."));
                it.value()->setFocus();
                return;
            }
            values.insert(it.key(), text);
        }
        result = expandWorkflow(plan, values);
        if (result) dialog.accept();
        else message->setText(tr("Fill every input. Each expanded goal and criterion must fit on one line of up to 1024 characters."));
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    edits.value(plan.inputs.first().id)->setFocus();
    if (dialog.exec() != QDialog::Accepted) return {};
    return result;
}

}  // namespace je
