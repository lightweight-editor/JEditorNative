#pragma once

#include "core/RunConfig.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <utility>

namespace je {

/// Run Anything（連按兩下 Ctrl）輸入的一行指令解讀後的結果。
/// What one Run Anything (double Ctrl) command line turns into.
struct RunAnythingCommand {
    /// Python：以專案直譯器跑的設定（腳本、模組、pytest，可除錯）；Interpreter：直接把參數交給專案
    /// 直譯器（python -c、互動模式）；External：其他程式，從參數清單啟動，不經過 shell。
    /// Python: a configuration run by the project interpreter (a script, a module or pytest, which can be
    /// debugged); Interpreter: arguments handed straight to the project interpreter (python -c, the REPL);
    /// External: any other program, started from an argument list, never through a shell.
    enum class Kind { Invalid, Python, Interpreter, External };

    Kind kind = Kind::Invalid;
    /// Python 時的暫時設定，名稱就是指令本身 / The ad-hoc configuration for Python, named after the command.
    RunConfig config;
    /// External 時照輸入的程式名稱 / The program as typed, for External.
    QString program;
    QStringList arguments;
};

/// 拆開一行指令並分類：python／python3／py、pip、pytest、<file.py> 用專案直譯器，其餘照原樣執行。
/// Split and classify a command line: python / python3 / py, pip, pytest and <file.py> use the project
/// interpreter; anything else runs as typed.
RunAnythingCommand parseRunAnything(const QString& line);

/// 把參數接回 QProcess::splitCommand 能還原的一行（含空白或引號的參數加引號）。
/// Join arguments into a line QProcess::splitCommand splits back (quoting those with spaces or quotes).
QString joinCommandLine(const QStringList& arguments);

/// 下拉清單的一列 / One row of the suggestion list.
struct RunAnythingSuggestion {
    /// Template 只補進輸入框（還缺參數），其他的選了就執行。
    /// A Template only fills the input (an argument is still missing); everything else runs when chosen.
    enum class Kind { Configuration, Recent, File, Module, Test, NpmScript, Template, Command };

    Kind kind = Kind::Command;
    /// 指令，或 Configuration 的設定名稱 / The command line, or the configuration's name.
    QString text;
    /// 右側的灰字（設定的種類）/ The grey text on the right (a configuration's kind).
    QString detail;

    friend bool operator==(const RunAnythingSuggestion&, const RunAnythingSuggestion&) = default;
};

/// 建議清單的來源，開啟彈出視窗時取一次 / The sources of the suggestions, taken once when the popup opens.
struct RunAnythingInputs {
    /// 設定名稱與種類 / Configuration names and their kinds.
    QList<std::pair<QString, QString>> configurations;
    /// 最近的指令，最新的在前 / Recent commands, newest first.
    QStringList recents;
    /// 專案裡的 Python 檔，相對於專案根目錄，以 / 分隔 / The project's Python files, relative to the root, / separated.
    QStringList pythonFiles;
    /// package.json 的 scripts / The scripts of package.json.
    QStringList npmScripts;
};

inline constexpr int kRunAnythingRecentLimit = 50;
inline constexpr int kRunAnythingSuggestionLimit = 100;

/// 依輸入的文字產生建議：符合的設定、最近指令、指令補完，最後是輸入的那行本身。
/// The suggestions for what was typed: matching configurations, recent commands, completions and
/// finally the typed line itself.
QList<RunAnythingSuggestion> runAnythingSuggestions(const QString& query, const RunAnythingInputs& inputs,
                                                    int limit = kRunAnythingSuggestionLimit);

/// 把一行指令放到最近清單最前面（去掉重複，最多 limit 筆）/ Put a command first in the recent list.
QStringList pushRunAnythingRecent(QStringList recents, const QString& command, int limit = kRunAnythingRecentLimit);

/// 由 Python 檔路徑得到可用 -m 執行的模組名稱（a/b.py → a.b，a/__main__.py → a）。
/// The module names runnable with -m from Python file paths (a/b.py → a.b, a/__main__.py → a).
QStringList pythonModules(const QStringList& pythonFiles);

/// package.json 裡 scripts 的名稱，依字母排序 / The script names of a package.json, alphabetically.
QStringList npmScriptNames(const QByteArray& packageJson);

/// 連按兩下同一個修飾鍵（Ctrl、Shift）：兩次都只按這個鍵、中間沒有別的鍵或滑鼠，且在間隔內放開。
/// 同一事件在應用程式過濾器裡會出現好幾次（沿父元件傳遞），重複的按下與放開不會多算。
/// A double tap of one modifier (Ctrl, Shift): both presses of that key alone, with no other key or mouse
/// button between them, released within the interval. One event reaches an application filter several
/// times as it propagates to parents; repeated presses and releases never count twice.
class DoubleTapDetector {
public:
    explicit DoubleTapDetector(int intervalMs) : intervalMs_(intervalMs) {}

    void setInterval(int intervalMs) { intervalMs_ = intervalMs; }
    void press(quint64 timestampMs);
    /// 完成連按時回傳 true / True when this release completes the double tap.
    bool release(quint64 timestampMs);
    /// 別的鍵或滑鼠打斷 / Another key or a mouse button breaks the tap.
    void interrupt();

private:
    bool within(quint64 from, quint64 to) const;

    int intervalMs_;
    bool down_ = false;
    bool clean_ = false;
    bool armed_ = false;
    quint64 downAt_ = 0;
    quint64 armedAt_ = 0;
};

}  // namespace je
