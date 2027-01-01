#pragma once

#include "core/RemoteHost.h"

#include <QHash>
#include <QJsonArray>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <atomic>
#include <optional>

namespace je {

class ProjectLayout;

/// 執行前要先做的一件事，對應 PyCharm 設定頁下方的「Before launch」清單。
/// One task to finish before a launch, like the "Before launch" list of a PyCharm configuration.
struct BeforeLaunchTask {
    /// 先跑另一個執行設定，或一行外部指令（程式加參數，不經過 shell）。
    /// Run another configuration, or an external command (a program and arguments, never a shell).
    enum class Kind { RunConfiguration, ExternalCommand };

    Kind kind = Kind::ExternalCommand;
    /// 要先跑的執行設定名稱 / The name of the configuration to run first.
    QString configuration;
    /// 外部工具的名稱（從 PyCharm 匯入時保留）/ The external tool's name (kept from a PyCharm import).
    QString name;
    QString program;
    /// 以 QProcess::splitCommand 拆開 / Split with QProcess::splitCommand.
    QString arguments;
    /// 空白表示專案根目錄 / Empty means the project root.
    QString workingDirectory;

    friend bool operator==(const BeforeLaunchTask&, const BeforeLaunchTask&) = default;
};

/// 一個執行設定，對應 PyCharm 的 Run Configuration（Python 腳本、模組或 pytest）。
/// One run configuration, like PyCharm's: a Python script, a module or pytest.
struct RunConfig {
    /// Tests 是 PyCharm 的「Python tests」：有 pytest 就用 pytest，否則用 unittest。
    /// Tests is PyCharm's "Python tests": pytest when it is installed, otherwise unittest.
    /// DjangoServer、DjangoManage、Flask 與 FastApi 是 PyCharm Professional 的網頁框架設定（見 core/FrameworkRun）。
    /// DjangoServer, DjangoManage, Flask and FastApi are PyCharm Professional's web framework configurations
    /// (see core/FrameworkRun).
    enum class Kind {
        Script, Module, Pytest, Unittest, Doctest, Tests, Tox, Sphinx, Trial, Nose, Shell,
        DjangoServer, DjangoManage, Flask, FastApi
    };

    QString name;
    Kind kind = Kind::Script;
    /// 腳本路徑、模組名稱，或 pytest 的目標（路徑或節點 id，空白表示全部）。
    /// The script path, the module name, or the pytest target (a path or node id; empty for all).
    QString target;
    QString parameters;
    QString interpreterOptions;
    /// 空白表示專案根目錄 / Empty means the project root.
    QString workingDirectory;
    /// 以分號分隔的 NAME=value / NAME=value pairs separated by semicolons.
    QString environment;
    QString envFile;
    /// Shell 必填 / Required for shell scripts, otherwise defaults to project Python.
    QString interpreter;
    /// Sphinx 的輸出資料夾 / Sphinx build output directory.
    QString outputDirectory;
    /// 依序在啟動前完成；任何一件失敗就不啟動 / Finished in order before the launch; any failure cancels it.
    QList<BeforeLaunchTask> beforeLaunch;
    /// PyCharm 的「Activate tool window」：啟動時把 Run 視窗帶到前面。
    /// PyCharm's "Activate tool window": bring the Run window forward on launch.
    bool activateToolWindow = true;
    /// 網頁框架的位址；空白與 0 表示預設（127.0.0.1；Django 與 FastAPI 8000，Flask 5000）。
    /// The web framework's address; empty and 0 mean the defaults (127.0.0.1; 8000 for Django and FastAPI,
    /// 5000 for Flask).
    QString host;
    int port = 0;
    /// Django 的 DJANGO_SETTINGS_MODULE，空白時讓 manage.py 自己決定 / Django's DJANGO_SETTINGS_MODULE; empty
    /// leaves it to manage.py.
    QString settingsModule;
    /// 不自動重新載入：Django --noreload、Flask --no-reload、uvicorn 不加 --reload；除錯時一律打開。
    /// No automatic reload: Django --noreload, Flask --no-reload, uvicorn without --reload; always on when debugging.
    bool noReload = false;
    /// Flask 的除錯模式（--debug）/ Flask's debug mode (--debug).
    bool frameworkDebug = false;

    friend bool operator==(const RunConfig&, const RunConfig&) = default;
};

/// 實際要啟動的程式 / What is actually started.
struct RunCommand {
    QString program;
    QStringList arguments;
    QString workingDirectory;
    QProcessEnvironment environment;
    /// 非空時改用這條原生命令列（外掛經 cmd.exe 執行批次檔時）/ When set, this native command line is used (a plugin's batch file through cmd.exe).
    QString nativeArguments;
    /// 在這台主機上執行：路徑仍是本機鏡像的路徑，environment 只含執行設定指定的變數；ConsoleProcess 啟動時才換成遠端的
    /// 指令（見 core/RemoteRun）。
    /// Run on this host: paths stay those of the local mirror and environment holds only what the configuration sets.
    /// ConsoleProcess turns it into the remote command when it starts (see core/RemoteRun).
    std::optional<RemoteHost> remote;
    /// 經由 SSH 把遠端的這個埠接到本機同一個埠（網頁框架用）；0 表示不接。
    /// Forward this remote port to the same local one over SSH, for web frameworks; 0 forwards nothing.
    int forwardedPort = 0;
    /// 啟動後先寫進 stdin 的內容 / Written to stdin first, right after the start.
    QByteArray input;
    /// 準備不出指令（program 是空的）時的原因 / Why there is no command, when program is empty.
    QString error;
    /// 只用於本機序列偵錯。最後幾個參數是完整節點，目標從 0 起算，-1 表示最後一項。
    /// Local sequence debugging only. The last arguments are full node IDs. The target is zero-based, -1 for the last.
    QStringList orderedCases;
    int targetCase = -1;
};

QString runKindName(RunConfig::Kind kind);
/// 這種設定跑的是測試（結果進 Tests 視窗）/ Whether this kind runs tests, whose results go to the Tests window.
bool isTestKind(RunConfig::Kind kind);
RunConfig::Kind runKindFromName(const QString& name);

/// 由設定組出指令：相對路徑以專案根目錄為準，先套 .env 檔，再套設定裡的變數。
/// Build the command for a configuration: relative paths are taken from the project root, the .env
/// file applies first and the configuration's own variables after it.
RunCommand buildRunCommand(const RunConfig& config, const QString& projectRoot, const QString& interpreter,
                           const QProcessEnvironment& base);
enum class RunPreparationMode { Launch, Preview };
RunCommand buildRunCommand(const RunConfig& config, const ProjectLayout& layout, const QString& interpreter,
                           const QProcessEnvironment& base, QString* error = nullptr,
                           RunPreparationMode mode = RunPreparationMode::Launch);

/// 解析 .env 檔：KEY=value、可加 export、單雙引號、# 註解。
/// Parse a .env file: KEY=value, an optional export, single or double quotes, # comments.
QList<std::pair<QString, QString>> parseDotEnv(const QString& text);

/// 解析 "A=1;B=2" / Parse "A=1;B=2".
QList<std::pair<QString, QString>> parseEnvironmentList(const QString& text);

QJsonArray runConfigsToJson(const QList<RunConfig>& configs);
QList<RunConfig> runConfigsFromJson(const QJsonArray& array);

/// 讀 PyCharm 專案（.idea/workspace.xml 或 .idea/runConfigurations/*.xml）裡的 Python 與 pytest 執行設定，
/// 把 $PROJECT_DIR$ 換成實際路徑。
/// Read the Python and pytest run configurations of a PyCharm project (.idea/workspace.xml or
/// .idea/runConfigurations/*.xml), with $PROJECT_DIR$ replaced by the real path.
QList<RunConfig> parsePyCharmRunConfigs(const QString& xml, const QString& projectRoot);

/// 讀一個專案資料夾裡所有 PyCharm 執行設定，名稱不重複 / Every PyCharm run configuration of a project folder, unique by name.
struct RunImport {
    QList<RunConfig> items;
    bool limited = false;
};

RunImport importPyCharmRunConfigs(const QString& projectRoot, const std::atomic_bool* cancel = nullptr);

/// 單一檔案的暫時設定（Run Current File）/ The temporary configuration for one file (Run Current File).
RunConfig configForFile(const QString& path);

}  // namespace je
