#pragma once

#include "core/WorkflowFormat.h"

#include <QMap>
#include <QSet>

namespace je {

enum class WorkflowSourceKind { Auto, Json, Yaml, Markdown, Instructions, Script, Command, Ci, Report };

struct WorkflowCandidate {
    enum Kind { Definition, Manual, Instruction, Check, CiStep, Report, Decision, Reference };
    Kind kind = Manual;
    int line = 1;
    QString field = {};
    QString group = {};
    QString title = {};
    QString reason = {};
    QString job = {};
    QStringList upstream = {};
    int step = -1;
};

struct WorkflowSource {
    WorkflowSourceKind kind = WorkflowSourceKind::Auto;
    QString path;
    QByteArray digest;
    qsizetype bytes = 0;
    QString original = {};
    QString error = {};
    QList<WorkflowCandidate> rows = {};
    std::optional<WorkflowDefinition> plan = {};
    int reported = 0;
    int failed = 0;
    int skipped = 0;
};

struct WorkflowChoice {
    enum Use { Step, Review, Check, Goal, Criterion, Attachment };
    int source = 0;
    int row = 0;
    Use use = Step;
    QString id = {};
    QString text = {};
    QString destination = {};
};

struct WorkflowSelections {
    QList<WorkflowChoice> choices;
    QMap<int, QString> prefixes = {};
    bool sequential = true;
    bool omitMissing = false;
    bool reviewed = false;
};

struct WorkflowImportNotes {
    struct Source {
        QByteArray digest;
        QList<int> lines;
        int excluded = 0;
        int rewritten = 0;
        int reportStep = -1;
        int reported = 0;
        int failed = 0;
        int skipped = 0;
        // 僅供確認前重讀，不屬於本機記事。 / Only for rechecking the source before save. Never persisted.
        QString origin = {};
        qsizetype bytes = 0;
    };
    QList<Source> sources;
    QString summary() const;
};

struct WorkflowDraft {
    WorkflowDefinition plan;
    WorkflowImportNotes notes;
    QString error;
    QStringList differences;
};

// 不解析指令，檔案只讀取使用者指定的路徑。讀檔與指定專案的核對皆在背景執行。
// Commands remain opaque. Read only the chosen files and perform project checks on a worker.
WorkflowSource inspectWorkflowSource(const QByteArray& bytes, WorkflowSourceKind kind, const QString& path = {},
                                     const QString& project = {});
WorkflowSource readWorkflowSource(const QString& path, WorkflowSourceKind kind, const QString& project = {});
QString workflowSourceProblem(const QList<WorkflowSource>& sources);
QString verifyWorkflowSources(const QList<WorkflowSource>& sources);
WorkflowDraft composeWorkflow(const WorkflowDefinition& initial, const QList<WorkflowSource>& sources, const WorkflowSelections& selected);
QString workflowStepId(const QString& title, const QSet<QString>& taken = {});

}  // namespace je
