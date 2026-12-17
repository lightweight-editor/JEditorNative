#pragma once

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

/// PyCharm 的 New Project：位置、純 Python 專案、新的 .venv（uv 或 venv）或現有直譯器、main.py 範例與 git init。
/// 建立的每一步都是非同步的處理程序，進度寫在對話框裡，不會卡住介面。
/// PyCharm's New Project: location, a pure Python project, a new .venv (uv or venv) or an existing
/// interpreter, the main.py sample and git init. Each step runs as an asynchronous process with its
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
    void createVirtualEnvironment();
    void writeWelcomeScript();
    void initGit();
    void finish();
    void fail(const QString& message);
    void runStep(const QStringList& command, const std::function<void()>& next, const QString& failure);
    void log(const QString& text);

    QLineEdit* location_;
    QRadioButton* newEnvironment_;
    QComboBox* baseInterpreter_;
    QComboBox* existingInterpreter_;
    QCheckBox* welcomeScript_;
    QCheckBox* gitRepository_;
    QPlainTextEdit* progress_;
    QPushButton* createButton_ = nullptr;
    QProcess* process_ = nullptr;
    QLabel* noPython_ = nullptr;
    QString projectPath_;
};

}  // namespace je
