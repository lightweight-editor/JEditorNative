#include "ui/SyncRequirementsDialog.h"

#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kMinimumWidthUnits = 32;

}  // namespace

SyncRequirementsDialog::SyncRequirementsDialog(const QString& path, const SyncOptions& options, QWidget* parent)
    : QDialog(parent), path_(new QLineEdit(path, this)), policy_(new QComboBox(this)),
      removeUnused_(new QCheckBox(tr("Remove unused requirements"), this)),
      keepExisting_(new QCheckBox(tr("Keep existing version specifier if it matches the installed version"), this)) {
    setWindowTitle(tr("Sync Python Requirements"));
    setMinimumWidth(uiUnit() * kMinimumWidthUnits);
    path_->setObjectName(QStringLiteral("requirementsPath"));
    policy_->setObjectName(QStringLiteral("requirementsPolicy"));
    // 順序與 PyCharm 相同，資料是 VersionPolicy / The same order as PyCharm; the data is the VersionPolicy.
    policy_->addItem(tr("Strong equality (==)"), static_cast<int>(VersionPolicy::Exact));
    policy_->addItem(tr("Greater or equal (>=)"), static_cast<int>(VersionPolicy::Minimum));
    policy_->addItem(tr("Compatible (~=)"), static_cast<int>(VersionPolicy::Compatible));
    policy_->addItem(tr("Don't specify version"), static_cast<int>(VersionPolicy::None));
    policy_->setCurrentIndex(std::max(0, policy_->findData(static_cast<int>(options.policy))));
    removeUnused_->setChecked(options.removeUnused);
    keepExisting_->setChecked(options.keepExisting);
    auto* browse = new QToolButton(this);
    browse->setText(QStringLiteral("…"));
    browse->setToolTip(tr("Choose the requirements file"));
    auto* pathRow = new QHBoxLayout;
    pathRow->addWidget(path_, 1);
    pathRow->addWidget(browse);
    auto* form = new QFormLayout;
    form->addRow(tr("Package requirements file:"), pathRow);
    form->addRow(tr("Version in requirements:"), policy_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(removeUnused_);
    layout->addWidget(keepExisting_);
    layout->addStretch(1);
    layout->addWidget(buttons);
    connect(browse, &QToolButton::clicked, this, &SyncRequirementsDialog::browse);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const auto updateOk = [this, buttons] { buttons->button(QDialogButtonBox::Ok)->setEnabled(!path_->text().trimmed().isEmpty()); };
    connect(path_, &QLineEdit::textChanged, this, updateOk);
    updateOk();
}

QString SyncRequirementsDialog::path() const {
    return path_->text().trimmed();
}

SyncOptions SyncRequirementsDialog::options() const {
    SyncOptions options;
    options.policy = static_cast<VersionPolicy>(policy_->currentData().toInt());
    options.removeUnused = removeUnused_->isChecked();
    options.keepExisting = keepExisting_->isChecked();
    return options;
}

void SyncRequirementsDialog::browse() {
    const QString chosen = QFileDialog::getSaveFileName(this, tr("Package Requirements File"), path(),
                                                        tr("Requirements files (*.txt *.in);;All files (*)"), nullptr,
                                                        QFileDialog::DontConfirmOverwrite);
    if (!chosen.isEmpty()) {
        path_->setText(chosen);
    }
}

}  // namespace je
