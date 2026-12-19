#include "ui/RefactorDialogs.h"
#include "ui/ItemViewKeys.h"

#include "ui/CodeEditor.h"
#include "ui/DiffView.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QShortcut>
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

QString operationText(const RefactorOperation& operation, const QDir& root) {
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
    return QObject::tr("Change %1  (%2 → %3 lines)").arg(path).arg(operation.linesBefore).arg(operation.linesAfter);
}

QDialogButtonBox* okCancel(QDialog* dialog, const QString& okText) {
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(okText);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return buttons;
}

}  // namespace

RefactorPreviewDialog::RefactorPreviewDialog(const RefactorResult& result, const QString& projectRoot, QWidget* parent)
    : QDialog(parent), result_(result), list_(new QListWidget(this)) {
    setWindowTitle(tr("Refactoring Preview"));
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    const QDir root(projectRoot);
    for (qsizetype i = 0; i < result_.operations.size(); ++i) {
        const RefactorOperation& operation = result_.operations[i];
        auto* item = new QListWidgetItem(operationText(operation, root), list_);
        item->setData(kOperationRole, static_cast<int>(i));
    }
    auto* layout = new QVBoxLayout(this);
    auto* summary = new QLabel(result_.description.isEmpty() ? tr("Refactoring") : result_.description, this);
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    layout->addWidget(new QLabel(tr("Double-click a change to see the difference."), this));
    layout->addWidget(list_, 1);
    layout->addWidget(okCancel(this, tr("Do Refactor")));
    activateOnReturn(list_);
    connect(list_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) { showDiff(item->data(kOperationRole).toInt()); });
}

void RefactorPreviewDialog::showDiff(int row) {
    const RefactorOperation& operation = result_.operations.at(row);
    if (operation.kind != RefactorOperation::Kind::Write) {
        return;
    }
    const QString name = QFileInfo(operation.path).fileName();
    showSideBySideDiff(this, name, tr("Before"), operation.before, tr("After"), operation.text);
}

TypeMigrationDialog::TypeMigrationDialog(const QString& name, const QString& type, QWidget* parent)
    : QDialog(parent), type_(new QLineEdit(type, this)),
      related_(new QCheckBox(tr("Update matching annotations at direct uses"), this)) {
    setObjectName(QStringLiteral("typeMigration"));
    setWindowTitle(tr("Type Migration"));
    auto* layout = new QVBoxLayout(this);
    auto* label = new QLabel(tr("New type for %1").arg(name), this);
    label->setBuddy(type_);
    layout->addWidget(label);
    layout->addWidget(type_);
    related_->setChecked(true);
    layout->addWidget(related_);
    auto* buttons = okCancel(this, tr("Preview Changes"));
    layout->addWidget(buttons);
    auto* preview = buttons->button(QDialogButtonBox::Ok);
    const auto validate = [this, preview, type] {
        preview->setEnabled(!replacement().isEmpty() && type != replacement());
    };
    connect(type_, &QLineEdit::textChanged, this, validate);
    validate();
    type_->selectAll();
    type_->setFocus();
}

QString TypeMigrationDialog::replacement() const {
    return type_->text().trimmed();
}

bool TypeMigrationDialog::updateRelated() const {
    return related_->isChecked();
}

ExtractionBar::ExtractionBar(CodeEditor* editor, const QString& title, const QString& suggestion, bool supportsSimilar)
    : QFrame(editor->viewport()), editor_(editor), name_(new QLineEdit(suggestion, this)),
      options_(new QPushButton(tr("Options"), this)), choices_(new QWidget(this)),
      similar_(new QCheckBox(tr("Replace matching expressions"), choices_)),
      preview_(new QCheckBox(tr("Preview changes"), choices_)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setAutoFillBackground(true);
    setFrameShape(QFrame::StyledPanel);
    name_->setObjectName(QStringLiteral("refactorName"));
    name_->setAccessibleName(tr("Name"));
    choices_->setObjectName(QStringLiteral("refactorOptions"));
    similar_->setObjectName(QStringLiteral("similar"));
    preview_->setObjectName(QStringLiteral("preview"));
    auto* form = new QVBoxLayout(this);
    form->addWidget(new QLabel(title, this));
    auto* row = new QHBoxLayout;
    row->addWidget(name_, 1);
    options_->setCheckable(true);
    options_->setToolTip(tr("In-place Refactoring Options (Alt+Shift+O)"));
    row->addWidget(options_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel, this);
    row->addWidget(buttons);
    form->addLayout(row);
    auto* checks = new QVBoxLayout(choices_);
    checks->setContentsMargins(0, 0, 0, 0);
    checks->addWidget(similar_);
    checks->addWidget(preview_);
    similar_->setVisible(supportsSimilar);
    form->addWidget(choices_);
    choices_->hide();
    connect(options_, &QPushButton::toggled, this, [this](bool checked) {
        choices_->setVisible(checked);
        reposition();
    });
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, &QWidget::close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QWidget::close);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, &ExtractionBar::submit);
    connect(name_, &QLineEdit::returnPressed, this, &ExtractionBar::submit);
    reposition();
    show();
    name_->setFocus();
    name_->selectAll();
}

void ExtractionBar::reposition() {
    adjustSize();
    const QRect cursor = editor_->cursorRect();
    const int x = qBound(0, cursor.left(), qMax(0, parentWidget()->width() - width()));
    const int y = cursor.bottom() + height() <= parentWidget()->height() ? cursor.bottom() : qMax(0, cursor.top() - height());
    move(x, y);
}

void ExtractionBar::toggleOptions() {
    options_->toggle();
}

void ExtractionBar::requirePreview() {
    preview_->setChecked(true);
    preview_->setEnabled(false);
}

void ExtractionBar::submit() {
    const QString name = name_->text().trimmed();
    if (!name.isEmpty() && !isHidden()) {
        close();
        editor_->setFocus();
        emit applyRequested(name, similar_->isChecked(), preview_->isChecked());
    }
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
    auto* hint = new QLabel(tr("Existing parameters keep their names; the value at call sites applies to new ones."), this);
    hint->setWordWrap(true);
    layout->addWidget(hint);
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
