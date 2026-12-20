#pragma once

#include "core/RunConfig.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

namespace je {

/// PyCharm Professional 的網頁框架執行設定：Django 伺服器與 manage.py 工作、Flask 與 FastAPI（uvicorn）。
/// 只用 QtCore；介面在 ui/MainWindowRunFrameworks.cpp 與 ui/RunConfigDialog.cpp。
/// PyCharm Professional's web framework run configurations: the Django server and manage.py tasks, Flask and
/// FastAPI (uvicorn). QtCore only; the UI lives in ui/MainWindowRunFrameworks.cpp and ui/RunConfigDialog.cpp.

/// Django 伺服器、manage.py 工作、Flask 或 FastAPI / The Django server, a manage.py task, Flask or FastAPI.
bool isFrameworkKind(RunConfig::Kind kind);
/// 會開本機伺服器的種類（有位址與重新載入的選項）/ The kinds that serve on a local address (with reload options).
bool isServerKind(RunConfig::Kind kind);

/// 沒有指定時的主機與埠號 / The host and port used when none is given.
QString frameworkHost(const RunConfig& config);
int frameworkPort(const RunConfig& config);

/// python 之後的參數（直譯器選項除外）；相對路徑以工作目錄或專案根目錄為準。
/// The arguments after python (interpreter options excluded); relative paths are taken from the working
/// directory or the project root.
QStringList frameworkArguments(const RunConfig& config, const QString& projectRoot);

/// 除錯用的版本：重新載入器會另開子程序，偵錯器接不到，所以關掉；Flask 也關掉 Werkzeug 自己的除錯頁。
/// The variant used for debugging: the reloader starts a child process the debugger never sees, so it goes;
/// Flask also loses Werkzeug's own debugger page.
RunConfig configForDebugger(const RunConfig& config);

/// 專案裡找到的框架，已填好的執行設定（Django 伺服器放最前面）。
/// The frameworks found in a project, as prefilled run configurations (the Django server first).
struct FrameworkScan {
    QList<RunConfig> configs;
    bool limited = false;
};

/// 掃描專案根目錄與下兩層的 .py 檔（略過隱藏資料夾與虛擬環境）找 manage.py、Flask(__name__) 與 FastAPI()。
/// 會讀檔：在工作執行緒上呼叫。
/// Scan the .py files of the project root and two folder levels below (hidden folders and virtual environments
/// skipped) for manage.py, Flask(__name__) and FastAPI(). Reads files: call it on a worker thread.
FrameworkScan detectWebFrameworks(const QString& root, const std::atomic_bool* cancel = nullptr);

/// 「+」選單的空白範本 / The blank template the "+" menu adds.
RunConfig frameworkTemplate(RunConfig::Kind kind);

/// 這個 Django 設定上跑 manage.py 工作（沿用 manage.py、設定模組、環境與直譯器）。
/// A manage.py task run with this Django configuration's manage.py, settings module, environment and interpreter.
RunConfig manageTaskConfig(const RunConfig& django, const QString& task);

/// Tools › Run manage.py Task… 的補完清單 / The completion list of Tools › Run manage.py Task….
const QStringList& manageTaskSuggestions();

/// 輸出這一行第 column 個字元上的網址，給瀏覽器開；0.0.0.0 與 [::] 換成本機位址。沒有時回傳空字串。
/// The URL at character column of an output line, ready for a browser; 0.0.0.0 and [::] become the local
/// address. Empty when there is none.
QString consoleUrlAt(const QString& line, qsizetype column);

/// 把 PyCharm 的 Django server、Flask server、FastAPI 與「以 uvicorn 模組執行」的 Python 設定轉成對應種類；
/// option 會取代 $PROJECT_DIR$，environment 是 NAME=value 清單。不認得的回傳 false，維持原本的處理。
/// Map PyCharm's Django server, Flask server, FastAPI and "uvicorn module" Python configurations to their kinds;
/// option replaces $PROJECT_DIR$ and environment holds NAME=value entries. Returns false for anything else, which
/// keeps the existing handling.
bool applyPyCharmFramework(const QString& type, const std::function<QString(const char*)>& option,
                           const QStringList& environment, const QString& projectRoot, RunConfig& config);

}  // namespace je
