#include "ui/RefactorDialogs.h"

#include "ui/DiffView.h"
#include "ui/UiMetrics.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kDialogWidth = 640;
constexpr int kDialogHeight = 420;
constexpr int kOperationRole = Qt::UserRole + 1;
constexpr int kOriginalRole = Qt::UserRole + 2;
constexpr int kNameColumn = 0;
constexpr int kDefaultColumn = 1;
constexpr int kValueColumn = 2;

QString operationText(const RefactorOperation& operation, const QDir& root, const QString& before) {
    const QString path = QDir::toNativeSeparators(root.relativeFilePath(operation.path));
    switch (operation.kind) {
    case RefactorOperation::Kind::Move:
        return QObject::tr("Move %1 → %2").arg(path, QDir::toNativeSeparators(root.relativeFilePath(operation.target)));
    case RefactorOperation::Kind::Remove:
        return QObject::tr("Delete %1").arg(path);
    case RefactorOperation::Kind::Create:
    case RefactorOperation::Kind::MakeDirectory:
        return QObject::tr("Create %1").arg(path);
    case RefactorOperation::Kind::Write:
        break;
    }
    const auto lines = [](const QString& text) { return text.isEmpty() ? 0 : static_cast<int>(text.count(u'\n')) + 1; };
    return QObject::tr("Change %1  (%2 → %3 lines)").arg(path).arg(lines(before)).arg(lines(operation.text));
}

QDialogButtonBox* okCancel(QDialog* dialog, const QString& okText) {
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(okText);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return buttons;
}

}  // namespace

RefactorPreviewDialog::RefactorPreviewDialog(const RefactorResult& result, std::function<QString(const QString&)> currentText,
                                             const QString& projectRoot, QWidget* parent)
    : QDialog(parent), result_(result), currentText_(std::move(currentText)), list_(new QListWidget(this)) {
    setWindowTitle(tr("Refactoring Preview"));
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    const QDir root(projectRoot);
    for (qsizetype i = 0; i < result_.operations.size(); ++i) {
        const RefactorOperation& operation = result_.operations[i];
        const QString before = operation.kind == RefactorOperation::Kind::Write ? currentText_(operation.path) : QString();
        auto* item = new QListWidgetItem(operationText(operation, root, before), list_);
        item->setData(kOperationRole, static_cast<int>(i));
    }
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(result_.description.isEmpty() ? tr("Refactoring") : result_.description, this));
    layout->addWidget(new QLabel(tr("Double-click a change to see the difference."), this));
    layout->addWidget(list_, 1);
    layout->addWidget(okCancel(this, tr("Do Refactor")));
    connect(list_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) { showDiff(item->data(kOperationRole).toInt()); });
}

void RefactorPreviewDialog::showDiff(int row) {
    const RefactorOperation& operation = result_.operations.at(row);
    if (operation.kind != RefactorOperation::Kind::Write) {
        return;
    }
    const QString name = QFileInfo(operation.path).fileName();
    showSideBySideDiff(this, name, tr("Before"), currentText_(operation.path), tr("After"), operation.text);
}

ChangeSignatureDialog::ChangeSignatureDialog(const QString& function, const QList<SignatureParameter>& parameters,
                                             QWidget* parent)
    : QDialog(parent), table_(new QTableWidget(0, 3, this)) {
    setWindowTitle(tr("Change Signature of %1").arg(function));
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    table_->setHorizontalHeaderLabels({tr("Name"), tr("Default value"), tr("Value at call sites")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (const SignatureParameter& parameter : parameters) {
        addRow(parameter);
    }
    auto* buttons = new QHBoxLayout;
    const auto button = [this, buttons](const QString& text, const std::function<void()>& slot) {
        auto* pushButton = new QPushButton(text, this);
        connect(pushButton, &QPushButton::clicked, this, slot);
        buttons->addWidget(pushButton);
    };
    button(tr("Add"), [this] { addRow({-1, QStringLiteral("parameter"), QString(), QString()}); });
    button(tr("Remove"), [this] { table_->removeRow(table_->currentRow()); });
    button(tr("Move Up"), [this] { moveRow(-1); });
    button(tr("Move Down"), [this] { moveRow(1); });
    buttons->addStretch(1);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Existing parameters keep their names; the value at call sites applies to new ones."), this));
    layout->addWidget(table_, 1);
    layout->addLayout(buttons);
    layout->addWidget(okCancel(this, tr("Refactor")));
}

void ChangeSignatureDialog::addRow(const SignatureParameter& parameter) {
    const int row = table_->rowCount();
    table_->insertRow(row);
    auto* name = new QTableWidgetItem(parameter.name);
    name->setData(kOriginalRole, parameter.originalIndex);
    // 既有參數的名稱與預設值由 rope 保留，這裡不能改 / rope keeps existing names and defaults; not editable here.
    const bool existing = parameter.originalIndex >= 0;
    auto* defaultValue = new QTableWidgetItem(parameter.defaultValue);
    auto* value = new QTableWidgetItem(parameter.callValue);
    for (QTableWidgetItem* item : {name, defaultValue, value}) {
        if (existing) {
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
        }
    }
    table_->setItem(row, kNameColumn, name);
    table_->setItem(row, kDefaultColumn, defaultValue);
    table_->setItem(row, kValueColumn, value);
}

void ChangeSignatureDialog::moveRow(int direction) {
    const int row = table_->currentRow();
    const int target = row + direction;
    if (row < 0 || target < 0 || target >= table_->rowCount()) {
        return;
    }
    for (int column = 0; column < table_->columnCount(); ++column) {
        QTableWidgetItem* moving = table_->takeItem(row, column);
        table_->setItem(row, column, table_->takeItem(target, column));
        table_->setItem(target, column, moving);
    }
    table_->setCurrentCell(target, kNameColumn);
}

QList<SignatureParameter> ChangeSignatureDialog::parameters() const {
    QList<SignatureParameter> result;
    for (int row = 0; row < table_->rowCount(); ++row) {
        SignatureParameter parameter;
        parameter.originalIndex = table_->item(row, kNameColumn)->data(kOriginalRole).toInt();
        parameter.name = table_->item(row, kNameColumn)->text().trimmed();
        parameter.defaultValue = table_->item(row, kDefaultColumn)->text().trimmed();
        parameter.callValue = table_->item(row, kValueColumn)->text().trimmed();
        result.append(parameter);
    }
    return result;
}

MethodChooserDialog::MethodChooserDialog(const QString& title, const QList<std::pair<QString, MethodInfo>>& methods,
                                         bool checkAll, QWidget* parent)
    : QDialog(parent), methods_(methods), list_(new QListWidget(this)) {
    setWindowTitle(title);
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    for (const auto& [owner, method] : methods_) {
        auto* item = new QListWidgetItem(QStringLiteral("%1.%2(%3)").arg(owner, method.name, method.parameters), list_);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(checkAll || method.isAbstract ? Qt::Checked : Qt::Unchecked);
    }
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(list_, 1);
    layout->addWidget(okCancel(this, tr("OK")));
}

QList<MethodInfo> MethodChooserDialog::chosen() const {
    QList<MethodInfo> result;
    for (int row = 0; row < list_->count(); ++row) {
        if (list_->item(row)->checkState() == Qt::Checked) {
            result.append(methods_[row].second);
        }
    }
    return result;
}

}  // namespace je
