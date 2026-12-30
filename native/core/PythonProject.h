#pragma once

#include "core/NavigationHistory.h"

namespace je {

/// 位置使用編輯器的 UTF-16 欄位，成員與連線都能直接回到宣告處。
/// Columns are editor UTF-16 offsets. Both members and edges can jump to their declarations.
struct PythonMember {
    enum Kind { Field, Method, Function, Class };
    Kind kind;
    QString name;
    NavigationPoint point;
};

struct PythonDependency {
    int target = -1;
    NavigationPoint point;
};

struct PythonEntity {
    QString name;
    NavigationPoint point;
    QList<PythonMember> members;
    QList<PythonDependency> dependencies;
};

struct PythonRoute {
    enum Framework { Django, Flask, FastAPI };
    Framework framework = Django;
    QString method;
    QString pattern;
    QString handler;
    QString name;
    NavigationPoint point;
    NavigationPoint target;  // 找不到本機處理函式時留空 / Empty for an unresolved local handler.
};

/// 索引只保留同一張圖內的關聯。目標為 modules 或 classes 的索引，循環不會持有物件。
/// Each edge indexes the same list as its source (modules or classes). Cycles never own objects.
struct PythonProject {
    QList<PythonEntity> modules;
    QList<PythonEntity> classes;
    QList<PythonRoute> routes;
    int skipped = 0;
    bool limited = false;
    bool cancelled = false;
};

}  // namespace je
