#include "ui/ProjectStructurePage.h"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {
namespace {

constexpr int kPath = 0;
constexpr int kRole = 1;

}  // namespace

QString folderRoleName(FolderRole role) {
    switch (role) {
    case FolderRole::Content: return ProjectStructurePage::tr("Content Root");
    case FolderRole::Sources: return ProjectStructurePage::tr("Sources Root");
    case FolderRole::Tests: return ProjectStructurePage::tr("Test Sources Root");
    case FolderRole::Excluded: return ProjectStructurePage::tr("Excluded");
    }
    Q_UNREACHABLE();
}

ProjectStructurePage::ProjectStructurePage(const ProjectLayout& project, QWidget* parent)
    : SettingsPage(parent), draft_(project), folders_(new QTreeWidget(this)), remove_(new QPushButton(tr("Remove"), this)),
      feedback_(new QLabel(this)) {
    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(this);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    if (project.root().isEmpty()) {
        intro->setText(tr("Open a project to configure its folders."));
        layout->addStretch();
        folders_->hide();
        remove_->hide();
        feedback_->hide();
        return;
    }
    intro->setText(tr("Run and Debug add content, source and test folders to PYTHONPATH. "
                      "Excluded folders are skipped during indexing."));
    folders_->setRootIsDecorated(false);
    folders_->setHeaderLabels({tr("Folder"), tr("Mark as")});
    folders_->header()->setStretchLastSection(false);
    folders_->header()->setSectionResizeMode(kPath, QHeaderView::Stretch);
    folders_->header()->setSectionResizeMode(kRole, QHeaderView::ResizeToContents);
    folders_->setTextElideMode(Qt::ElideMiddle);
    layout->addWidget(folders_, 1);
    auto* buttons = new QHBoxLayout;
    auto* add = new QPushButton(tr("Add Folder…"), this);
    buttons->addWidget(add);
    buttons->addWidget(remove_);
    buttons->addStretch();
    layout->addLayout(buttons);
    feedback_->setWordWrap(true);
    feedback_->setTextFormat(Qt::PlainText);
    layout->addWidget(feedback_);
    connect(add, &QPushButton::clicked, this, &ProjectStructurePage::addFolder);
    connect(remove_, &QPushButton::clicked, this, &ProjectStructurePage::removeFolder);
    connect(folders_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        remove_->setEnabled(item && item != folders_->topLevelItem(0));
    });
    refreshRows(project.root());
}

QString ProjectStructurePage::title() const {
    return tr("Project Structure");
}

void ProjectStructurePage::apply() {
    if (!draft_.root().isEmpty()) {
        emit layoutApplied(draft_);
    }
}

void ProjectStructurePage::addFolder() {
    const auto path = QFileDialog::getExistingDirectory(this, tr("Add Folder"), draft_.root());
    if (path.isEmpty()) {
        return;
    }
    if (!draft_.roleAt(path) && !draft_.mark(path, FolderRole::Content)) {
        feedback_->setText(tr("Choose a subfolder or a separate folder outside the project."));
        return;
    }
    refreshRows(path);
}

void ProjectStructurePage::removeFolder() {
    const auto* current = folders_->currentItem();
    if (current && draft_.remove(current->data(kPath, Qt::UserRole).toString())) {
        refreshRows(draft_.root());
    }
}

void ProjectStructurePage::refreshRows(const QString& selection) {
    folders_->clear();
    appendRow({draft_.root(), FolderRole::Content}, true, true);
    const auto roots = draft_.roots();
    for (const auto& folder : draft_.folders()) {
        appendRow(folder, false, roots.contains(folder.path));
    }
    for (int row = 0; row < folders_->topLevelItemCount(); ++row) {
        auto* item = folders_->topLevelItem(row);
        if (item->data(kPath, Qt::UserRole).toString() == selection) {
            folders_->setCurrentItem(item);
            break;
        }
    }
    feedback_->setText(tr("Removing an external folder also removes its nested marks. Files are kept on disk."));
}

void ProjectStructurePage::appendRow(const ProjectFolder& folder, bool primary, bool topLevel) {
    auto* item = new QTreeWidgetItem(folders_);
    const auto path = !primary && draft_.inPrimaryRoot(folder.path)
                          ? QDir(draft_.root()).relativeFilePath(folder.path)
                          : folder.path;
    item->setText(kPath, QDir::toNativeSeparators(path));
    item->setToolTip(kPath, QDir::toNativeSeparators(folder.path));
    item->setData(kPath, Qt::UserRole, folder.path);
    if (primary) {
        item->setText(kRole, folderRoleName(FolderRole::Content));
        return;
    }
    auto* role = new QComboBox(folders_);
    role->setAccessibleName(tr("Mark as"));
    for (const auto kind : {FolderRole::Content, FolderRole::Sources, FolderRole::Tests, FolderRole::Excluded}) {
        if (kind != FolderRole::Excluded || !topLevel) {
            role->addItem(folderRoleName(kind), static_cast<int>(kind));
        }
    }
    role->setCurrentIndex(role->findData(static_cast<int>(folder.role)));
    folders_->setItemWidget(item, kRole, role);
    connect(role, &QComboBox::currentIndexChanged, this, [this, role, path = folder.path] {
        draft_.mark(path, static_cast<FolderRole>(role->currentData().toInt()));
    });
}

}  // namespace je
