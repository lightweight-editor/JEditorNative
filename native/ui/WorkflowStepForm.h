#pragma once

#include "core/WorkflowDefinition.h"

#include <QWidget>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QTableWidget;

namespace je::workflowUi {

class StepForm final : public QWidget {
    Q_OBJECT

public:
    explicit StepForm(const QString& project);
    void display(const WorkflowDefinition& plan, int index);
    void applyTo(WorkflowStep& step) const;
    void enterGoal();
    void setId(const QString& id);

signals:
    void edited();
    void renameRequested(const QString& id);

private:
    QWidget* common();
    QWidget* handoff();
    QWidget* check();
    void visibility();
    void choosePath(bool folder);
    void addCriterion();
    void addPrerequisite(int index);
    void prerequisites(const WorkflowDefinition& plan, int index);

    QString project_;
    QLineEdit* id_ = nullptr;
    QPlainTextEdit* goal_ = nullptr;
    QLineEdit* needs_ = nullptr;
    QComboBox* addNeed_ = nullptr;
    QComboBox* type_ = nullptr;
    QWidget* handoff_ = nullptr;
    QComboBox* role_ = nullptr;
    QPlainTextEdit* scope_ = nullptr;
    QTableWidget* criteria_ = nullptr;
    QWidget* check_ = nullptr;
    QComboBox* mode_ = nullptr;
    QLineEdit* slot_ = nullptr;
    QWidget* ordered_ = nullptr;
    QPlainTextEdit* order_ = nullptr;
    QSpinBox* target_ = nullptr;
};

}  // namespace je::workflowUi
