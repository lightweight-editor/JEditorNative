#pragma once

#include <QDateTime>
#include <QList>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

namespace je {

/// 啟動時要不要開這個資料夾當專案：空的、不存在的，或是程式自己的安裝資料夾都不開，改顯示歡迎畫面。
/// Whether a folder should open as the project at start-up: an empty, missing one, or the program's
/// own installation folder does not; the welcome screen shows instead.
bool shouldOpenAsProject(const QString& root, const QString& applicationDir);

/// 新專案的預設上層資料夾（像 PyCharm 的 ~/PycharmProjects）/ The default parent of new projects.
QString defaultProjectsDirectory(const QString& home);

/// 不和既有資料夾衝突的專案名稱：pythonProject、pythonProject1… / A project name that is not taken yet.
QString suggestProjectName(const QString& parent, const std::function<bool(const QString&)>& exists);

/// PyCharm 新專案的 main.py 範例 / The main.py sample PyCharm puts in a new project.
QString welcomeScript();

/// 新專案的範本：純 Python，或用 gpiozero 控制 LED 與按鈕的 Raspberry Pi 專案。
/// The template of a new project: pure Python, or a Raspberry Pi project that drives an LED and a button with gpiozero.
/// Django、Flask 與 FastAPI 是 PyCharm Professional 的網頁專案範本（見 core/FrameworkTemplates.cpp）。
/// Django, Flask and FastAPI are PyCharm Professional's web project templates (see core/FrameworkTemplates.cpp).
enum class ProjectTemplate { PurePython, RaspberryPiGpio, Django, Flask, FastApi };

/// 範本要寫的一個檔案（相對於專案資料夾）/ One file a template writes, relative to the project folder.
struct ProjectFile {
    QString path;
    QString text;
};

/// 範本的檔案；純 Python 專案只在 welcome 為真時寫 main.py，Raspberry Pi 專案一律寫 main.py、requirements.txt 與 README.md。
/// The files of a template. A pure Python project writes main.py only when welcome is true; a Raspberry Pi project
/// always writes main.py, requirements.txt and README.md.
QList<ProjectFile> projectTemplateFiles(ProjectTemplate kind, bool welcome);

/// 網頁框架範本的最小骨架、requirements.txt，以及 .run/ 裡對應的共用執行設定（開專案時自動匯入）；
/// 其他範本回傳空清單。
/// A web framework template's minimal skeleton, requirements.txt and the matching shared run configuration in
/// .run/ (imported when the project opens); empty for the other templates.
QList<ProjectFile> frameworkTemplateFiles(ProjectTemplate kind);

/// 建立虛擬環境的指令：有 uv 用 uv，否則用基礎直譯器的 venv 模組；第一個元素是程式。
/// The command that creates a virtual environment: uv when available, otherwise the base
/// interpreter's venv module; the first element is the program.
QStringList venvCommand(const QString& baseInterpreter, const QString& target, const QString& uv);

/// 建立專案環境的工具；Automatic 是原本的行為（有 uv 用 uv，否則 venv）。
/// The tool that creates a project environment; Automatic is the original behaviour (uv when found,
/// otherwise venv).
enum class EnvironmentTool { Automatic, Venv, Uv, Virtualenv, Conda };

/// 選單裡的順序 / The order offered in the choice.
const QList<EnvironmentTool>& environmentTools();
/// 設定裡存的名稱（"auto"、"venv"、"uv"、"virtualenv"、"conda"）；不認得的名稱當成 Automatic。
/// The name kept in the settings; an unknown name reads as Automatic.
QString environmentToolName(EnvironmentTool tool);
EnvironmentTool environmentToolFromName(const QString& name);

/// 找到的環境工具程式（空字串表示沒有）/ The environment programs that were found (empty when missing).
struct EnvironmentPrograms {
    QString uv;
    QString virtualenv;
    QString conda;
};

/// 找 uv、virtualenv 與 conda/mamba（CONDA_EXE、PATH、常見安裝位置）。只接受絕對路徑，並略過專案裡的
/// 程式，免得開了別人的專案就執行它放的執行檔。會碰檔案系統：在工作執行緒上呼叫。
/// Find uv, virtualenv and conda/mamba (CONDA_EXE, PATH, the usual install folders). Only absolute
/// paths count and programs inside the project are skipped, so opening someone else's project never
/// runs an executable it ships. Touches the file system: call it on a worker thread.
EnvironmentPrograms findEnvironmentPrograms(const QProcessEnvironment& environment, const QString& projectRoot,
                                            const std::function<bool(const QString&)>& exists);

/// 這個工具現在能不能用（venv 與 Automatic 只需要基礎直譯器；virtualenv 沒有程式時改用模組）。
/// Whether the tool can be used now (venv and Automatic need only the base interpreter; virtualenv
/// falls back to the module when its program is missing).
bool environmentToolAvailable(EnvironmentTool tool, const EnvironmentPrograms& programs);

/// 建立環境的要求；pythonVersion 是 conda 用的 "3.12"，空字串時讓 conda 自己挑。
/// A request to create an environment; pythonVersion is the "3.12" conda is given, empty to let conda
/// choose.
struct EnvironmentRequest {
    EnvironmentTool tool = EnvironmentTool::Automatic;
    QString baseInterpreter;
    QString target;
    QString pythonVersion;
};

/// 建立環境的指令，第一個元素是程式；需要的工具不在時回傳空清單。
/// The command that creates the environment, program first; empty when the tool it needs is missing.
QStringList environmentCommand(const EnvironmentRequest& request, const EnvironmentPrograms& programs);

/// `python --version` 輸出的次版本 "3.12"；取不到時回傳空字串。
/// The "3.12" version from `python --version` output; empty when there is none.
QString pythonVersionForConda(const QString& versionOutput);

/// 新專案與「建立 .venv」共用的環境工具設定 / The environment tool setting shared by New Project and Create .venv.
inline constexpr char kEnvironmentToolKey[] = "newProject/environmentTool";

/// 建好的環境裡的直譯器：conda 在 Windows 把 python.exe 放在環境根目錄，不在 Scripts。
/// The interpreter inside a created environment: on Windows conda puts python.exe at the environment
/// root, not in Scripts.
QString environmentInterpreter(const QString& environmentDir, EnvironmentTool tool);

/// 新建 Python 檔的範本變數 / The variables of the new Python file template.
struct TemplateContext {
    QString name;
    QString projectName;
    QString user;
    QDateTime now;
};

/// 展開檔案範本裡的 ${NAME}、${PROJECT_NAME}、${USER}、${DATE}、${TIME}、${YEAR}…；不認得的照原樣留著。
/// Expand ${NAME}, ${PROJECT_NAME}, ${USER}, ${DATE}, ${TIME}, ${YEAR}… in a file template; unknown
/// variables stay as they are.
QString expandFileTemplate(const QString& text, const TemplateContext& context);

/// 存檔時去掉行尾空白的範圍 / Which lines lose their trailing whitespace on save.
enum class TrailingSpaces { None, Modified, All };

TrailingSpaces trailingSpacesFromName(const QString& name);
QString trailingSpacesName(TrailingSpaces mode);

/// 一行內容的雜湊，用來判斷存檔後改過哪些行（只存雜湊，比存整份文字省記憶體）。
/// The hash of a line's content, used to tell which lines changed since the last save; keeping only
/// hashes costs far less memory than keeping the text.
QSet<size_t> lineHashes(const QString& text);

/// 存檔前的整理：去掉行尾空白（全部或只有改過的行，游標所在行保留，像 PyCharm）、結尾補換行。
/// The clean-up before a save: strip trailing whitespace (everywhere or only on changed lines,
/// keeping the caret's line as PyCharm does) and end the file with a line break.
QString cleanUpForSave(const QString& text, TrailingSpaces mode, const QSet<size_t>& savedLines, int caretLine,
                       bool ensureFinalNewline);

}  // namespace je
