#pragma once

#include "core/ProjectLifecycle.h"

#include <QDialog>
#include <QStringList>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QRadioButton;

namespace je {

/// PyCharm 的 New Project：位置、專案類型（純 Python 或 Raspberry Pi GPIO 範本）、新的 .venv（venv、uv、virtualenv 或 conda）或現有直譯器、main.py 範例與 git init。
/// 建立的每一步都是非同步的處理程序，進度寫在對話框裡，不會卡住介面。
/// PyCharm's New Project: location, the project type (pure Python or the Raspberry Pi GPIO template), a new .venv (venv, uv, virtualenv or conda)
/// or an existing interpreter, the main.py sample and git init. Each step runs as an asynchronous process with its
/// progress written into the dialog, so the interface never blocks.
class NewProjectDialog : public QDialog {
    Q_OBJECT

public:
    explicit NewProjectDialog(QWidget* parent = nullptr);
    ~NewProjectDialog() override;

    /// 建好的專案資料夾（對話框接受之後才有）/ The created project folder, once the dialog was accepted.
    QString projectPath() const { return projectPath_; }

private:
    QWidget* createInterpreterBox();
    void addInterpreter(const QString& python);
    void findInterpreters();
    void downloadPython();
    void create();
    void fillEnvironmentTools();
    void discoverEnvironmentTools();
    void updateEnvironmentChoices();
    EnvironmentTool currentEnvironmentTool() const;
    ProjectTemplate currentTemplate() const;
    void createVirtualEnvironment();
    void runEnvironmentCommand(const QString& base, const QString& pythonVersion);
    void writeWelcomeScript();
    void initGit();
    void finish();
    void fail(const QString& message);
    void runStep(const QStringList& command, const std::function<void()>& next, const QString& failure);
    void log(const QString& text);

    QLineEdit* location_;
    QComboBox* template_;
    QRadioButton* newEnvironment_;
    QComboBox* environmentTool_;
    QComboBox* baseInterpreter_;
    QComboBox* existingInterpreter_;
    QCheckBox* welcomeScript_;
    QCheckBox* gitRepository_;
    QPlainTextEdit* progress_;
    QPushButton* createButton_ = nullptr;
    QProcess* process_ = nullptr;
    QLabel* noPython_ = nullptr;
    QString projectPath_;
    // 目前這一步的輸出（conda 要從 python --version 取得版本）/ The current step's output; conda needs the
    // version from python --version.
    QString stepOutput_;
    EnvironmentPrograms programs_;
    bool programsFound_ = false;
};

}  // namespace je
