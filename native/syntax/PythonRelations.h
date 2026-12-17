#pragma once

#include "core/NavigationHistory.h"

#include <QHash>
#include <QStringList>

#include <atomic>

namespace je {

struct RelationRequest {
    NavigationPoint source;
    QString root;
    QStringList files;
    QStringList sourceRoots;
    QHash<QString, QString> buffers;
};

struct RelationTarget {
    QString label;
    NavigationPoint point;
};

struct MethodNode {
    RelationTarget target;
    QList<int> parents;
    QList<int> overrides;
};

struct PythonRelations {
    QList<MethodNode> methods;
    QList<RelationTarget> related;
    QString method;
    NavigationPoint firstBase;
    int root = -1;
    bool limited = false;
};

/// 只解析來源碼，永遠不匯入專案。無法確認的基底類別不會連到其他同名類別。
/// Inspect source without importing the project. Unresolved bases never match unrelated namesakes.
PythonRelations pythonRelations(const RelationRequest& request, const std::atomic_bool& cancel);

}  // namespace je
