#pragma once

#include <QDateTime>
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

/// 建立虛擬環境的指令：有 uv 用 uv，否則用基礎直譯器的 venv 模組；第一個元素是程式。
/// The command that creates a virtual environment: uv when available, otherwise the base
/// interpreter's venv module; the first element is the program.
QStringList venvCommand(const QString& baseInterpreter, const QString& target, const QString& uv);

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
