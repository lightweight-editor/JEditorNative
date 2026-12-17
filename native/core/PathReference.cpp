#include "core/PathReference.h"

#include <QDir>
#include <QFileInfo>
#include <QStringList>

namespace je {

namespace {

// LSP 的 SymbolKind：只有這些會出現在參照裡 / LSP SymbolKinds that take part in a reference.
constexpr int kKindClass = 5;
constexpr int kKindMethod = 6;
constexpr int kKindFunction = 12;

bool isScopeKind(int kind) {
    return kind == kKindClass || kind == kKindMethod || kind == kKindFunction;
}

}  // namespace

QString pathFromRoot(const QString& root, const QString& path) {
    const QString absolute = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    if (root.isEmpty()) {
        return absolute;
    }
    const QString relative = QDir(root).relativeFilePath(absolute);
    return relative.startsWith(QStringLiteral("..")) || QDir::isAbsolutePath(relative) ? absolute : relative;
}

QString pythonModuleName(const QString& root, const QString& path) {
    QString relative = pathFromRoot(root, path);
    if (QDir::isAbsolutePath(relative)) {
        relative = QFileInfo(path).fileName();
    }
    for (const QString& suffix : {QStringLiteral(".pyi"), QStringLiteral(".pyw"), QStringLiteral(".py")}) {
        if (relative.endsWith(suffix)) {
            relative.chop(suffix.size());
            break;
        }
    }
    if (relative == QStringLiteral("__init__") || relative.endsWith(QStringLiteral("/__init__"))) {
        relative.chop(QStringLiteral("__init__").size());
        if (relative.endsWith(u'/')) {
            relative.chop(1);
        }
    }
    // src 版面：src 是來源根目錄，不是套件的一部分 / The src layout: src is a source root, not a package.
    if (relative.startsWith(QStringLiteral("src/"))) {
        relative = relative.mid(QStringLiteral("src/").size());
    }
    return relative.replace(u'/', u'.');
}

QString enclosingSymbolPath(const QList<SymbolEntry>& symbols, int line) {
    // 符號依文件順序排列：維護一條以深度為索引的鏈，最後一個開始於 line 之前的定義決定結果
    // Symbols come in document order: keep a chain indexed by depth; the last definition starting at
    // or before line decides the result.
    QStringList chain;
    for (const SymbolEntry& symbol : symbols) {
        if (symbol.position.line > line) {
            break;
        }
        if (!isScopeKind(symbol.kind)) {
            continue;
        }
        while (chain.size() > symbol.depth) {
            chain.removeLast();
        }
        while (chain.size() < symbol.depth) {
            chain.append(QString());
        }
        chain.append(symbol.name);
    }
    chain.removeAll(QString());
    return chain.join(u'.');
}

QString copyReference(const QString& root, const QString& path, const QList<SymbolEntry>& symbols, int line) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != QStringLiteral("py") && suffix != QStringLiteral("pyi") && suffix != QStringLiteral("pyw")) {
        return QStringLiteral("%1:%2").arg(pathFromRoot(root, path)).arg(line + 1);
    }
    const QString module = pythonModuleName(root, path);
    const QString symbol = enclosingSymbolPath(symbols, line);
    if (symbol.isEmpty()) {
        return module;
    }
    return module.isEmpty() ? symbol : module + u'.' + symbol;
}

}  // namespace je
