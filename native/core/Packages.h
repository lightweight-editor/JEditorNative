#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

struct PackageInfo {
    QString name;
    QString version;
    friend bool operator==(const PackageInfo&, const PackageInfo&) = default;
};

/// 解析 `pip list --format=json`（uv 的輸出格式相同）/ Parse `pip list --format=json` (uv prints the same).
QList<PackageInfo> parsePackageList(const QByteArray& json);

/// 直譯器的環境裡是否有 pip（看 site-packages，不必啟動 Python）。
/// Whether the interpreter's environment has pip, judged from site-packages without starting Python.
bool interpreterHasPip(const QString& python);

/// 套件管理指令：有 pip 用 `python -m pip`，沒有而有 uv 時用 `uv pip --python`（uv 建的虛擬環境沒有 pip）。
/// arguments 是 pip 子命令，例如 {"install", "requests"}；第一個元素是要執行的程式。
/// The package command: `python -m pip` when pip is there, else `uv pip --python` when uv is available
/// (a venv made by uv has no pip). arguments is the pip subcommand, e.g. {"install", "requests"}; the
/// first element of the result is the program to run.
QStringList packageCommand(const QString& python, const QStringList& arguments, bool hasPip, const QString& uv);

/// 解析 `py -0p` 的輸出，取出直譯器路徑 / Parse the output of `py -0p` into interpreter paths.
QStringList parsePyLauncherList(const QString& output);

}  // namespace je
