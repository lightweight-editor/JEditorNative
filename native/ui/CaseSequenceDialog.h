#pragma once

#include "ui/SequenceRuns.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;

namespace je {

class CaseSequenceDialog final : public QDialog {
public:
    CaseSequenceDialog(QWidget* parent, SequenceRuns* runs, const SequenceSample& source, int reportIndex);
    TestConsole* sourceConsole() const;
    void useTrial(const SequenceSample& trial);
    void prepare(const SequenceSample& sample, const SequenceLink& link);

private:
    void addReport();
    void addPlan();
    void addHistory();
    void addControls();
    void load(const SequenceSample& source, int reportIndex = -1);
    void refresh();
    void refreshHistory();
    void refreshComparisons();
    const SequenceSample* failureBaseline(const SequenceSample& sample) const;
    void inspect();
    void setTarget(int index);
    void editPlan(const SequencePlan& plan);
    SequencePlan edited() const;
    SequencePlan request() const;
    void preview();
    void move(int offset);
    void insertPrerequisite();
    void reduce(bool first);
    void run();
    int selectedSession() const;
    void selectTrial(int session);
    void showTrial();
    void forget(bool all);
    void share();
    void verifyAll();
    void exportTrials();
    void importTrial();
    void openLocation(bool fixture);
    void message(const QString& text);

    SequenceRuns* runs_;
    SequenceSample source_;
    QMap<int, SequenceSample> comparisons_;
    int target_ = -1;
    SequencePlan initial_;
    QTabWidget* tabs_;
    QTreeWidget* steps_;
    QComboBox* comparison_;
    QPlainTextEdit* details_;
    QListWidget* order_;
    QPlainTextEdit* preview_;
    QComboBox* mode_;
    QTreeWidget* history_;
    QPushButton* counterexample_;
    QPlainTextEdit* observation_;
    QLabel* status_;
    QPushButton* run_;
    QPushButton* stop_;
    SequenceLink link_;
};

}  // namespace je
