#pragma once

#include "core/PythonPackages.h"
#include "ui/PackageListing.h"

#include <QList>
#include <QSet>
#include <QWidget>

#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class PyPiClient;

/// PyCharm 的 Python Packages 工具視窗：左邊是專案直譯器已安裝的套件與 PyPI 的搜尋結果，右邊是說明、
/// 版本與安裝、升級、移除。套件指令沿用 Python Interpreter 頁選的 pip／uv，以非同步 QProcess 執行，
/// 輸出顯示在下方；PyPI 經 curl 查詢。
/// PyCharm's Python Packages tool window: the project interpreter's installed packages and PyPI search
/// results on the left; the description, versions and Install, Upgrade and Delete on the right. Package
/// commands follow the pip or uv choice of the Python Interpreter page and run as asynchronous QProcesses
/// whose output shows below; PyPI is queried through curl.
class PythonPackagesPanel : public QWidget {
    Q_OBJECT

public:
    /// 由直譯器與 pip 子命令組出完整指令 / Builds the full command from the interpreter and a pip subcommand.
    using CommandBuilder = std::function<QStringList(const QString& python, const QStringList& arguments)>;

    /// curlCommand 空白時用系統的 curl；測試可給替身 / An empty curlCommand uses the system curl; tests pass a stand-in.
    PythonPackagesPanel(std::function<QString()> interpreter, const QString& projectRoot, QStringList curlCommand = {},
                        QWidget* parent = nullptr);
    ~PythonPackagesPanel() override;

    /// 測試用：換掉套件管理指令 / For tests: replace the package command.
    void setCommandBuilder(CommandBuilder builder);

    /// 重新列出已安裝的套件 / List the installed packages again.
    void refresh();
    void syncEnvironment(const QString& projectRoot);
    /// 查所有已安裝套件在 PyPI 上的最新版 / Look up the latest PyPI version of every installed package.
    void checkForUpdates();

protected:
    void showEvent(QShowEvent* event) override;

private:
    QWidget* createDetails();
    QLayout* createToolBar();
    void bindClient();
    void clearEnvironment();
    bool checkEnvironment();
    void populate();
    void addPyPiResult();
    void updateRow(QTreeWidgetItem* item);
    void onFetched(const QString& key);
    void onFailed(const QString& key, const QString& error);
    void showDetails();
    void showLinks(const PyPiProject& project);
    void updateButtons();
    QString selectedName() const;
    QString installedVersion(const QString& name) const;
    QString chosenVersion() const;
    void installChosen();
    void deleteSelected();
    void runPackageCommand(const QStringList& arguments);
    void runCommand(const QStringList& command, std::function<void(int)> done);
    void reportUpdateProgress();
    void appendLog(const QByteArray& text);

    std::function<QString()> interpreter_;
    QString projectRoot_;
    CommandBuilder commandBuilder_;
    QStringList curlCommand_;
    PyPiClient* client_ = nullptr;
    QLabel* environment_ = nullptr;
    PackageListing listing_;
    int revision_ = 0;
    QLineEdit* search_;
    QTimer* searchDelay_;
    QLabel* status_;
    QToolButton* refreshButton_ = nullptr;
    QToolButton* updatesButton_ = nullptr;
    QTreeWidget* list_;
    QTreeWidgetItem* installedGroup_ = nullptr;
    QTreeWidgetItem* pypiGroup_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* links_ = nullptr;
    QComboBox* versions_ = nullptr;
    QPushButton* install_ = nullptr;
    QPushButton* upgrade_ = nullptr;
    QPushButton* delete_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QList<PackageInfo> installed_;
    PackageEnvironment listed_;
    bool listReady_ = false;
    QSet<QString> updateChecks_;
    bool updatesChecked_ = false;
    QString failedKey_;
    QProcess* process_ = nullptr;
};

}  // namespace je
