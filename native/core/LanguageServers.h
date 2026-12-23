#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace je {

/// 依副檔名取得 LSP language id，不認得時回傳空字串。
/// The LSP language id for a file path, or an empty string when the suffix is unknown.
QString languageIdForPath(const QString& path);

/// 某語言預設要試的語言伺服器指令，依偏好排序。
/// The language-server commands tried for a language, most preferred first.
QList<QStringList> defaultServerCandidates(const QString& languageId);

/// 先試符合專案條件的外掛主伺服器，再試語言本身的預設值。
/// Project-matched primary servers from plugins precede the language's own defaults.
QList<QStringList> primaryServerCandidates(const QString& languageId, const QString& root);

/// 找到程式的絕對路徑，找不到時回傳空字串 / Finds a program's absolute path, or an empty string.
using ProgramFinder = std::function<QString(const QString& program)>;

/// 第一個找得到程式的候選指令，程式名換成絕對路徑；都找不到時回傳空清單。
/// The first candidate whose program can be found, with the program replaced by its absolute path;
/// an empty list when none can.
QStringList resolveServerCommand(const QList<QStringList>& candidates, const ProgramFinder& finder);

/// 先找 extraDirs（例如專案的虛擬環境），再找 PATH。
/// Looks in extraDirs first (a project's virtual environment, say), then on PATH.
QString findProgram(const QString& program, const QStringList& extraDirs);

/// 告訴 Python 語言伺服器專案用哪個直譯器：`ty` 區段給 ty，`python` 區段給 pyright 與 basedpyright。
/// 使用者在專案設定檔裡指定的環境仍然優先。直譯器空白時回傳空物件。
/// Tells a Python language server which interpreter the project uses: section `ty` for ty, `python` for pyright and
/// basedpyright. An environment named in the project's own configuration still wins. Empty without an interpreter.
QJsonObject pythonServerConfiguration(const QString& interpreter, bool wholeProject = false);

}  // namespace je
