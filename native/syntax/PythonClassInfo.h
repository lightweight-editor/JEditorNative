#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// 一個方法的樣子：產生 Override／Implement 用的骨架時要的資料。
/// What a method looks like: the data needed to generate an Override or Implement stub.
struct MethodInfo {
    QString name;
    /// 括號裡的參數原文，例如 "self, path: str, *, mode='r'" / The parameter text inside the parentheses.
    QString parameters;
    QString returnType;
    /// 呼叫 super() 時要傳的引數，例如 "path, mode=mode" / The arguments for the super() call.
    QString callArguments;
    QStringList decorators;
    bool isAbstract = false;
    bool isAsync = false;
};

struct ClassInfo {
    QString name;
    QStringList bases;
    /// 類別名稱所在的行（從 0 起算）/ The line of the class name, 0-based.
    int line = 0;
    /// 類別本體最後一行 / The last line of the class body.
    int endLine = 0;
    /// 本體敘述的縮排 / The indentation of the body's statements.
    QString bodyIndent;
    QList<MethodInfo> methods;
};

/// 包含某一行的最內層類別 / The innermost class containing a line.
std::optional<ClassInfo> pythonClassAt(const QString& source, int line);

/// 依名稱找類別（最先出現的那個）/ A class found by name, the first one in the file.
std::optional<ClassInfo> pythonClassNamed(const QString& source, const QString& name);

/// 一個定義（函式、類別或指定敘述）佔的行，Safe Delete 用 / The lines a definition occupies, for Safe Delete.
struct DefinitionSpan {
    QString name;
    int firstLine = 0;
    int lastLine = 0;
};

/// 游標所在名稱的定義（包含裝飾器）；游標不在定義的名稱上時回傳空值。
/// The definition whose name is at the caret, decorators included; nothing when the caret is not
/// on a definition's name.
std::optional<DefinitionSpan> pythonDefinitionAt(const QString& source, int line, int column);

/// 方法骨架：override 呼叫 super()，implement 用 pass；indent 是方法 def 的縮排。
/// A method stub: an override calls super(), an implementation uses pass; indent is the def's indentation.
QString pythonMethodStub(const MethodInfo& method, const QString& indent, bool implement, int indentWidth);

}  // namespace je
