#pragma once

#include "core/WorktreeComparison.h"
#include "ui/IntegrationDraftDialog.h"

#include <QDialog>

#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTableWidgetItem;
class QTreeWidget;
class QVBoxLayout;

namespace je {

class WorktreePairs final : public QDialog {
    Q_OBJECT

public:
    static constexpr int kMinimum = 3;
    static constexpr int kMaximum = 6;
    using OpenPair = std::function<void(QWidget*, const WorktreeComparison&)>;

    WorktreePairs(QWidget* parent, QList<GitWorktree> trees, QString checkpoints, OpenPair openPair);
    ~WorktreePairs() override;
    void done(int result) override;

private:
    struct Cell {
        QTableWidgetItem* item;
        std::shared_ptr<std::atomic_bool> token;
        WorktreeComparison result;
        PairSummary summary;
    };
    void populate();
    void refresh(int tree);
    void start(qsizetype index);
    void cancel();
    void filter();
    void updateButtons();
    qsizetype selected() const;

    QList<GitWorktree> trees_;
    QString checkpoints_;
    QList<Cell> cells_;
    QTableWidget* grid_;
    QComboBox* tree_;
    QLineEdit* path_;
    QPushButton* cancel_;
    QPushButton* retry_;
    QPushButton* open_;
    QLabel* status_;
};

class WorktreeIntegrationDialog final : public QDialog {
    Q_OBJECT

public:
    using Publish = std::function<void(const IntegrationReport&)>;
    WorktreeIntegrationDialog(QWidget* parent, const WorktreeComparison& comparison, QList<IntegrationSelection> selected,
                              const QList<GitWorktree>& trees, const QString& checkpoints, const QString& project, Publish publish,
                              const IntegrationDraftHooks& draft = {});
    ~WorktreeIntegrationDialog() override;
    void done(int result) override;

private:
    void layOutReview(QVBoxLayout* layout);
    void refresh();
    void stop();
    void fill();
    void preview();
    void edit();
    void updateButton();
    void openDraft();
    bool hasUnsavedDraft() const;
    qsizetype current() const;

    WorktreeComparison comparison_;
    QList<IntegrationSelection> selected_;
    QString checkpoints_;
    QString project_;
    IntegrationCheck check_;
    IntegrationDraftHooks draft_;
    QPointer<IntegrationDraftDialog> previewDraft_;
    QStringList adopted_;
    bool refreshRequired_ = false;
    std::shared_ptr<std::atomic_bool> token_;
    std::shared_ptr<std::atomic_bool> previewToken_;
    QComboBox* destination_;
    QLabel* status_;
    QTreeWidget* files_;
    QComboBox* decision_;
    QLineEdit* reason_;
    QPushButton* refresh_;
    QPushButton* publish_;
    QPushButton* adopt_;
    std::array<QPlainTextEdit*, 3> panes_;
};

}  // namespace je
