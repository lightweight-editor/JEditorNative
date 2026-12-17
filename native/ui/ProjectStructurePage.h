#pragma once

#include "core/ProjectLayout.h"
#include "ui/SettingsPage.h"

class QLabel;
class QPushButton;
class QTreeWidget;

namespace je {

QString folderRoleName(FolderRole role);

class ProjectStructurePage final : public SettingsPage {
    Q_OBJECT

public:
    explicit ProjectStructurePage(const ProjectLayout& project, QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

signals:
    void layoutApplied(const ProjectLayout& project);

private:
    void addFolder();
    void removeFolder();
    void refreshRows(const QString& selection);
    void appendRow(const ProjectFolder& folder, bool primary, bool topLevel);

    ProjectLayout draft_;
    QTreeWidget* folders_;
    QPushButton* remove_;
    QLabel* feedback_;
};

}  // namespace je
