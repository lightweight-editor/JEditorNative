#pragma once

#include "core/WorkflowImport.h"
#include "core/WorkflowLibrary.h"
#include "core/WorkflowRunFile.h"

#include <QObject>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class QVBoxLayout;

namespace je {

class WorkflowShelf final : public QObject {
    Q_OBJECT

public:
    WorkflowShelf(QTabWidget* tabs, QString project, QString config);
    void refresh(const QString& select = {});
    void fromDraft(const WorkflowDefinition& plan);
    void copy(const WorkflowDefinition& plan);
    void edit(const WorkflowDefinition& plan);
    void share(const WorkflowDefinition& plan);
    void locate(const QString& workflow, const QByteArray& digest);

signals:
    void notice(const QString& message);
    void useRequested(const WorkflowDefinition& plan);
    void openRequested(const QString& run);
    void draftRequested();
    void restored();

private:
    void createTemplates(QVBoxLayout* layout);
    void createRuns(QVBoxLayout* layout);
    void actions(QVBoxLayout* layout);
    void selectTemplate();
    void filter();
    void toggleArchive();
    void save(const WorkflowDefinition& plan, const WorkflowTemplate& expected,
              const std::optional<WorkflowDefinition>& imported = {}, const WorkflowImportNotes& notes = {},
              const QString& path = {});
    void propose(WorkflowDefinition plan, std::optional<WorkflowDefinition> imported, const WorkflowImportNotes& notes,
                 const QString& path = {});
    void importSources();
    void team();
    void compare();
    void openRun();
    void setLoading(bool loading);
    void newTemplate(const WorkflowDefinition& initial = {});

    QTabWidget* tabs_;
    const QString project_;
    const WorkflowLibrary library_;
    QList<WorkflowTemplate> entries_;
    QList<WorkflowListing> runs_;
    WorkflowTemplate current_;
    std::optional<WorkflowDefinition> plan_;
    quint64 generation_ = 0;
    QLineEdit* search_;
    QCheckBox* archived_;
    QListWidget* templates_;
    QComboBox* versions_;
    QPlainTextEdit* preview_;
    QWidget* tools_;
    QPushButton* use_;
    QPushButton* archive_;
    QTreeWidget* history_;
    QWidget* templatesPage_;
    QWidget* runsPage_;
};

}  // namespace je
