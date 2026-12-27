#include "ui/AgentHandoffDialog.h"

#include "core/ReviewComments.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

using Kind = HandoffItem::Kind;
constexpr int kMaxRules = HandoffDraft::kMaxRules;

QStringList readRules(const QString& text) {
    QStringList rules;
    for (const auto& line : text.split(u'\n', Qt::SkipEmptyParts)) {
        const auto path = QDir::fromNativeSeparators(line.trimmed());
        if (!path.isEmpty() && !rules.contains(path)) {
            rules.append(path);
        }
        if (rules.size() > kMaxRules) {
            break;
        }
    }
    return rules;
}

struct Terms {
    QString root;
    const HandoffHistory& history;
    HandoffDraft draft;
    QPlainTextEdit* scope = new QPlainTextEdit;
    QComboBox* previous = new QComboBox;
    QLabel* conflicts = new QLabel;
    QComboBox* evidence = new QComboBox;
    QLineEdit* criterion = new QLineEdit;
    QListWidget* criteria = new QListWidget;
    QList<HandoffItem> conditions;
    QPushButton* ok = nullptr;

    void choosePath(bool directory, bool protect) const;
    void addPaths(QVBoxLayout* layout, const ReviewCommentStore& comments);
    void updateScope() const;
    void addCriteria(QVBoxLayout* layout);
    void addCondition(HandoffItem item);
    QList<HandoffItem> values() const;
};

void Terms::choosePath(bool directory, bool protect) const {
    const QString path = directory ? QFileDialog::getExistingDirectory(scope, AgentHandoffDialog::tr("Select a folder"), root)
                                   : QFileDialog::getOpenFileName(scope, AgentHandoffDialog::tr("Select a file"), root);
    if (!path.isEmpty()) {
        scope->appendPlainText((protect ? QStringLiteral("!") : QString()) + QDir(root).relativeFilePath(path) +
                               (directory ? QStringLiteral("/") : QString()));
    }
}

void Terms::addPaths(QVBoxLayout* layout, const ReviewCommentStore& comments) {
    layout->addWidget(new QLabel(AgentHandoffDialog::tr("One project path per line. End folders with / and prefix protected paths with !.")));
    scope->setObjectName(QStringLiteral("handoffScope"));
    scope->setPlaceholderText(QStringLiteral("src/\n!src/config.py"));
    scope->setPlainText(draft.scope().join(u'\n'));
    layout->addWidget(scope);
    auto* tools = new QHBoxLayout;
    layout->addLayout(tools);
    const auto pick = [&](const QString& text, bool dir, bool protect) {
        auto* button = new QPushButton(text);
        QObject::connect(button, &QPushButton::clicked, scope, [this, dir, protect] { choosePath(dir, protect); });
        tools->addWidget(button);
    };
    pick(AgentHandoffDialog::tr("Add file…"), false, false);
    pick(AgentHandoffDialog::tr("Add folder…"), true, false);
    pick(AgentHandoffDialog::tr("Protect file…"), false, true);
    auto* paths = new QComboBox;
    paths->addItem(AgentHandoffDialog::tr("Add a file from review…"));
    for (int id : draft.commentIds()) {
        if (const auto* comment = comments.find(id); comment && validScopePath(comment->path) &&
            !comment->path.startsWith(u'!') && paths->findText(comment->path) < 0) {
            paths->addItem(comment->path);
        }
    }
    paths->setVisible(paths->count() > 1);
    paths->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    layout->addWidget(paths);
    QObject::connect(paths, &QComboBox::activated, scope, [this, paths](int index) {
        if (index > 0) {
            scope->appendPlainText(paths->itemText(index));
            paths->setCurrentIndex(0);
        }
    });
    previous->addItem(AgentHandoffDialog::tr("Compare scope with…"), 0);
    for (const auto& receipt : history.retained()) {
        if (!receipt.scope.isEmpty()) {
            previous->addItem(QStringLiteral("#%1 · %2").arg(receipt.number).arg(receipt.terminal), receipt.number);
        }
    }
    tools->addWidget(previous, 1);
    conflicts->setTextFormat(Qt::PlainText);
    conflicts->setWordWrap(true);
    layout->addWidget(conflicts);
    QObject::connect(scope, &QPlainTextEdit::textChanged, scope, [this] { updateScope(); });
    QObject::connect(previous, &QComboBox::currentIndexChanged, scope, [this] { updateScope(); });
}

void Terms::updateScope() const {
    const auto rules = readRules(scope->toPlainText());
    const bool valid = rules.size() <= kMaxRules && std::all_of(rules.cbegin(), rules.cend(), validScopePath);
    ok->setEnabled(valid);
    QString message;
    if (!valid) {
        message = AgentHandoffDialog::tr("Use up to %1 relative paths within the project.").arg(kMaxRules);
    } else if (const auto* prior = history.find(previous->currentData().toInt())) {
        const auto common = scopeIntersections(rules, prior->scope);
        message = common.isEmpty() ? AgentHandoffDialog::tr("No shared paths") : AgentHandoffDialog::tr("Shared paths: %1").arg(common.join(QStringLiteral(", ")));
    }
    conflicts->setText(message);
}

void Terms::addCondition(HandoffItem item) {
    conditions.append(item);
    auto* entry = new QListWidgetItem(item.title + QStringLiteral(" · ") + item.body, criteria);
    entry->setCheckState(item.included ? Qt::Checked : Qt::Unchecked);
}

void Terms::addCriteria(QVBoxLayout* layout) {
    layout->addWidget(new QLabel(AgentHandoffDialog::tr("Acceptance criteria · uncheck a condition to remove it")));
    evidence->addItem(AgentHandoffDialog::tr("Manual check"));
    evidence->setObjectName(QStringLiteral("handoffEvidence"));
    for (int i = 0; i < draft.items.size(); ++i) {
        const auto& item = draft.items.at(i);
        if (item.kind == Kind::Criterion) {
            addCondition(item);
        } else if (item.included && (item.kind == Kind::Comment || item.kind == Kind::Failure)) {
            evidence->addItem(item.title, i);
        }
    }
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    criterion->setObjectName(QStringLiteral("handoffCondition"));
    criterion->setPlaceholderText(AgentHandoffDialog::tr("Expected behavior"));
    evidence->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto* add = new QPushButton(AgentHandoffDialog::tr("Add criterion"));
    add->setObjectName(QStringLiteral("addCriterion"));
    add->setEnabled(false);
    row->addWidget(criterion, 3);
    row->addWidget(evidence, 2);
    row->addWidget(add);
    layout->addWidget(criteria);
    QObject::connect(criterion, &QLineEdit::textChanged, add, [add](const QString& text) { add->setEnabled(!text.trimmed().isEmpty()); });
    QObject::connect(add, &QPushButton::clicked, criterion, [this] {
        HandoffItem item{Kind::Criterion, evidence->currentText(), criterion->text().trimmed()};
        if (evidence->currentIndex() > 0) {
            const auto& linked = draft.items.at(evidence->currentData().toInt());
            item.commentId = linked.commentId;
            item.nodeId = linked.nodeId;
        }
        addCondition(item);
        criterion->clear();
    });
    QObject::connect(criterion, &QLineEdit::returnPressed, add, &QPushButton::click);
}

QList<HandoffItem> Terms::values() const {
    QList<HandoffItem> result;
    for (const auto& rule : readRules(scope->toPlainText())) {
        result.append({Kind::Scope, rule.startsWith(u'!') ? AgentHandoffDialog::tr("Do not modify") : AgentHandoffDialog::tr("In scope"), rule});
    }
    for (int i = 0; i < conditions.size(); ++i) {
        if (criteria->item(i)->checkState() == Qt::Checked) {
            auto condition = conditions.at(i);
            condition.included = true;
            result.append(condition);
        }
    }
    return result;
}

}  // namespace

void AgentHandoffDialog::editTerms() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Scope and acceptance criteria"));
    dialog.resize(640, 440);
    auto* layout = new QVBoxLayout(&dialog);
    Terms terms{project_, history_, draft_};
    terms.addPaths(layout, *comments_);
    terms.addCriteria(layout);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    terms.ok = buttons->button(QDialogButtonBox::Ok);
    terms.updateScope();
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (!terms.criterion->text().trimmed().isEmpty()) {
            dialog.findChild<QPushButton*>(QStringLiteral("addCriterion"))->click();
        }
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        draft_.items.removeIf([](const auto& item) { return item.kind == Kind::Scope || item.kind == Kind::Criterion; });
        draft_.items.append(terms.values());
        populate();
    }
}

}  // namespace je
