#pragma once

#include "core/RunConfig.h"

#include <QDialog>
#include <QList>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QToolButton;

namespace je {

/// 編輯執行設定，像 PyCharm 的 Run/Debug Configurations：左邊清單、右邊表單。
/// Edits run configurations, like PyCharm's Run/Debug Configurations: a list on the left and a form
/// on the right.
class RunConfigDialog : public QDialog {
    Q_OBJECT

public:
    RunConfigDialog(const QList<RunConfig>& configs, const QString& projectRoot, const QString& selected,
                    QWidget* parent = nullptr);

    QList<RunConfig> configs() const { return configs_; }
    /// 對話框關閉時選取的設定名稱 / The configuration selected when the dialog closed.
    QString selectedName() const;

private:
    QWidget* createForm();
    QLineEdit* addPathField(QWidget* form, const QString& label, bool directory, QToolButton** button = nullptr);
    void updateTargetHints();
    void showConfig(int row);
    void storeCurrent();
    void addConfig();
    void copyConfig();
    void removeConfig();
    void importFromPyCharm();
    void refreshList(int selectRow);
    QString uniqueName(const QString& base) const;
    // 執行前的工作（Before launch）/ The before-launch tasks.
    void acceptIfValid();
    QWidget* createBeforeLaunch();
    void refreshTasks(int selectRow);
    void addRunTask();
    void addCommandTask();
    void editTask();
    void removeTask();
    void moveTask(int offset);
    bool chooseConfiguration(BeforeLaunchTask& task);
    bool editCommand(BeforeLaunchTask& task);
    QStringList cycleWith(const QList<BeforeLaunchTask>& tasks) const;
    void renameReferences(const QString& from, const QString& to);

    QList<RunConfig> configs_;
    QString projectRoot_;
    int current_ = -1;
    QListWidget* list_;
    QLineEdit* name_ = nullptr;
    QComboBox* kind_ = nullptr;
    QLineEdit* target_ = nullptr;
    QToolButton* targetBrowse_ = nullptr;
    QLineEdit* outputDirectory_ = nullptr;
    QLineEdit* parameters_ = nullptr;
    QLineEdit* interpreterOptions_ = nullptr;
    QLineEdit* workingDirectory_ = nullptr;
    QLineEdit* environment_ = nullptr;
    QLineEdit* envFile_ = nullptr;
    QLineEdit* interpreter_ = nullptr;
    QWidget* form_ = nullptr;
    /// 表單上這個設定的前置工作，存回時寫入 configs_ / The form's tasks, written back to configs_ on store.
    QList<BeforeLaunchTask> currentTasks_;
    QListWidget* tasks_ = nullptr;
    QCheckBox* activateToolWindow_ = nullptr;
};

}  // namespace je
