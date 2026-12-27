#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// 保留啟動路徑和目標檔資訊。同一個 Python 可以屬於兩個不同的虛擬環境。
/// Keep the launch path as well as the target metadata. Two virtual environments can link to the same Python.
struct PackageEnvironment {
    struct File {
        QString target;
        qint64 size = -1;
        QDateTime created;
        QDateTime modified;
        friend bool operator==(const File&, const File&) = default;
    };
    QString python;
    File executable;
    File configuration;
    bool isValid() const { return !python.isEmpty() && executable.size >= 0; }
    friend bool operator==(const PackageEnvironment&, const PackageEnvironment&) = default;
};

PackageEnvironment packageEnvironment(const QString& python);

struct PackageInfo {
    QString name;
    QString version;
    friend bool operator==(const PackageInfo&, const PackageInfo&) = default;
};

/// 解析 `pip list --format=json`（uv 的輸出格式相同）/ Parse `pip list --format=json` (uv prints the same).
QList<PackageInfo> parsePackageList(const QByteArray& json, bool* ok = nullptr);

/// 直譯器的環境裡是否有 pip（看 site-packages，不必啟動 Python）。
/// Whether the interpreter's environment has pip, judged from site-packages without starting Python.
bool interpreterHasPip(const QString& python);

/// 套件管理指令：有 pip 用 `python -m pip`，沒有而有 uv 時用 `uv pip --python`（uv 建的虛擬環境沒有 pip）。
/// arguments 是 pip 子命令，例如 {"install", "requests"}；第一個元素是要執行的程式。
/// The package command: `python -m pip` when pip is there, else `uv pip --python` when uv is available
/// (a venv made by uv has no pip). arguments is the pip subcommand, e.g. {"install", "requests"}; the
/// first element of the result is the program to run.
QStringList packageCommand(const QString& python, const QStringList& arguments, bool hasPip, const QString& uv);

/// 套件管理器的選擇：自動（上面的規則）、一律 pip、一律 uv（沒有 uv 時退回 pip）
/// The package manager choice: automatic (the rule above), always pip, or always uv (pip when uv is missing).
enum class PackageTool { Automatic, Pip, Uv };
QStringList packageCommandFor(PackageTool tool, const QString& python, const QStringList& arguments, bool hasPip,
                              const QString& uv);
/// 設定 python/packageManager 的值 / The python/packageManager setting.
PackageTool savedPackageTool();
void savePackageTool(PackageTool tool);
/// 依設定組出套件管理指令 / The package command for the saved choice.
QStringList preferredPackageCommand(const QString& python, const QStringList& arguments, bool hasPip, const QString& uv);

/// 解析 `py -0p` 的輸出，取出直譯器路徑 / Parse the output of `py -0p` into interpreter paths.
QStringList parsePyLauncherList(const QString& output);

}  // namespace je
