#pragma once

#include "ui/PackageListing.h"
#include "ui/SettingsPage.h"

#include <QStringList>

class QComboBox;
class QHBoxLayout;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QToolButton;
class QTreeWidget;

namespace je {

/// PyCharm 的 Python Interpreter：選專案的直譯器、建立 .venv、列出並安裝、移除、升級套件。
/// 所有 pip／uv 指令都是非同步的 QProcess，輸出顯示在頁面下方。
/// PyCharm's Python Interpreter page: choose the project's interpreter, create a .venv, and list,
/// install, remove or upgrade packages. Every pip or uv command is an asynchronous QProcess whose
/// output shows at the bottom of the page.
class InterpreterPage : public SettingsPage {
    Q_OBJECT

public:
    InterpreterPage(const QString& projectRoot, const QString& currentInterpreter, QWidget* parent = nullptr);
    ~InterpreterPage() override;

    QString title() const override;
    void apply() override;

private:
    QHBoxLayout* createPackageButtons();
    void addCandidate(const QString& python);
    void findLauncherInterpreters();
    void reloadCandidates();
    void replaceCandidates(const QStringList& paths);
    void clearPackages();
    void downloadPython();
    QString python() const;
    void refreshPackages();
    void installPackage();
    void uninstallPackage();
    bool checkEnvironment(const PackageEnvironment& expected);
    void runPackageCommand(const QStringList& arguments, const PackageEnvironment& expected);
    void runCommand(const QStringList& command, const std::function<void(int, const QByteArray&)>& done);
    void createVirtualEnvironment();
    QString selectedPackage() const;
    void setBusy(bool busy);
    PackageTool packageTool() const;

    QString projectRoot_;
    QComboBox* interpreter_;
    QTreeWidget* packages_;
    QPlainTextEdit* log_;
    QComboBox* packageTool_ = nullptr;
    QToolButton* rescan_ = nullptr;
    int candidateRevision_ = 0;
    PackageEnvironment listed_;
    PackageListing listing_;
    QList<QWidget*> selectors_;
    QList<QPushButton*> buttons_;
    QProcess* process_ = nullptr;
};

}  // namespace je
