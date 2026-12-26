#pragma once

#include "core/WorktreeComparison.h"

namespace je {

struct InterfaceFile {
    bool right;
    QString path, ancestor, current;
    std::optional<QString> integrated;
};

struct InterfaceChange {
    bool right;
    QString path, name, summary;
    OverlapRange ancestor, current;
    QStringList parameters;
};

struct InterfaceCall {
    InterfaceIssue issue;
    qsizetype change = 0;
    QString expression, integratedExpression, integratedReason, importText;
    int integratedLine = 0;
};

struct PythonInterfaces {
    QList<InterfaceChange> changes;
    QList<InterfaceCall> calls;
    QStringList skipped;
    std::optional<IntegrationReport> destination;
};

PythonInterfaces pythonInterfaceChanges(const QList<InterfaceFile>& files,
                                         const std::shared_ptr<std::atomic_bool>& cancelled = {});
PythonInterfaces inspectPythonInterfaces(WorktreeComparison pair, const QList<IntegrationSelection>& selected,
                                         const QString& destination, const QString& checkpoints,
                                         const std::shared_ptr<std::atomic_bool>& cancelled);

}  // namespace je
