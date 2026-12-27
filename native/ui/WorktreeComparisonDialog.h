#pragma once

#include "core/WorktreeComparison.h"
#include "ui/IntegrationDraftDialog.h"

#include <QDialog>
#include <QSet>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace je {

class DiffView;

class WorktreeComparisonDialog final : public QDialog {
    Q_OBJECT

public:
    WorktreeComparisonDialog(QWidget* parent, const GitWorktree& first, const QList<GitWorktree>& worktrees,
                             const QString& checkpoints, bool canCoordinate = false, const WorktreeComparison* sampled = nullptr,
                             const QString& project = {}, std::function<void(const IntegrationReport&)> publish = {},
                             const IntegrationDraftHooks& draft = {});
    ~WorktreeComparisonDialog() override;
    void done(int result) override;
    Coordination coordination() const;

private:
    void layOutFiles(QVBoxLayout* layout);
    void refresh();
    void fill();
    void preview(QTreeWidgetItem* item);
    void showContents(const WorktreePair& row, const WorktreeContent& left, const WorktreeContent& right);
    void clearPreview();
    void layOutAnalysis(QVBoxLayout* layout);
    void layOutSegment(bool canCoordinate);
    void analyze();
    void cancelAnalysis();
    void populateSegments();
    void filter();
    void navigate(int direction);
    void showSegment(QTreeWidgetItem* item);
    void saveOptions();
    void inspectIntegration();
    void inspectInterfaces();
    void markSources(QTreeWidgetItem* item, const WorktreePair& pair, const OverlapSegment* part = nullptr);
    QString instructions(QTreeWidgetItem* item) const;
    const OverlapSegment& segment(QTreeWidgetItem* item) const;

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
    std::shared_ptr<std::atomic_bool> analysisToken_;
    QList<OverlapAnalysis> analysis_;
    QList<QTreeWidgetItem*> overlaps_;
    QList<QTreeWidgetItem*> selected_;
    QPushButton* analyze_;
    QPushButton* previous_;
    QPushButton* next_;
    QCheckBox* only_;
    QLabel* counts_;
    QWidget* detail_;
    QPlainTextEdit* ancestor_;
    QPlainTextEdit* left_;
    QPlainTextEdit* right_;
    QComboBox* action_;
    QLineEdit* note_;
    QCheckBox* snippets_;
    QPushButton* review_;
    QPushButton* integrate_;
    QPushButton* interfaces_;
    Coordination interfaceDraft_;
    QSet<QTreeWidgetItem*> marked_;
    QList<GitWorktree> trees_;
    QString project_;
    std::function<void(const IntegrationReport&)> publish_;
    IntegrationDraftHooks draft_;
};

}  // namespace je
