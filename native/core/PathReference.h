#pragma once

#include "core/LspTypes.h"

#include <QList>
#include <QString>

namespace je {

/// 檔案相對於專案根目錄的路徑（以 / 分隔）；不在專案裡時回傳絕對路徑。
/// A file's path relative to the project root, '/'-separated; the absolute path when it is outside.
QString pathFromRoot(const QString& root, const QString& path);

/// Python 檔的模組名稱，例如 src/pkg/mod.py → pkg.mod；src 版面與 __init__.py 都處理。
/// The dotted module name of a Python file, e.g. src/pkg/mod.py → pkg.mod, handling the src layout
/// and __init__.py.
QString pythonModuleName(const QString& root, const QString& path);

/// 游標所在行的外層類別與函式，例如 Outer.Inner.method；不在任何定義裡時回傳空字串。
/// The classes and functions enclosing a line, e.g. Outer.Inner.method; empty outside any definition.
QString enclosingSymbolPath(const QList<SymbolEntry>& symbols, int line);

/// PyCharm 的 Copy Reference：Python 是 module.Class.method，其他檔案是 path:line。
/// PyCharm's Copy Reference: module.Class.method for Python, path:line for other files.
QString copyReference(const QString& root, const QString& path, const QList<SymbolEntry>& symbols, int line);

}  // namespace je
