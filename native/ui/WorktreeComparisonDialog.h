#pragma once

#include "core/WorktreeComparison.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace je {

class DiffView;

class WorktreeComparisonDialog final : public QDialog {
    Q_OBJECT

public:
    WorktreeComparisonDialog(QWidget* parent, const GitWorktree& first, const QList<GitWorktree>& worktrees, const QString& checkpoints);
    ~WorktreeComparisonDialog() override;

private:
    void layOutFiles(QVBoxLayout* layout);
    void refresh();
    void fill();
    void preview(QTreeWidgetItem* item);
    void showContents(const WorktreePair& row, const WorktreeContent& left, const WorktreeContent& right);
    void clearPreview();

    QString first_;
    QString checkpoints_;
    QLabel* firstLabel_;
    QComboBox* second_;
    QLabel* status_;
    QTreeWidget* files_;
    QVBoxLayout* preview_;
    QLabel* message_;
    DiffView* diff_ = nullptr;
    WorktreeComparison comparison_;
    std::shared_ptr<std::atomic_bool> cancelled_;
};

}  // namespace je
