#pragma once

#include "core/CodeQueries.h"

namespace je {

class CheckpointQueue;

class McpCodeTools final : public QObject {
public:
    using Reply = std::function<void(const QJsonObject&)>;
    using Resolve = std::function<QString(const QString&)>;
    struct Rename {
        WorkspaceEdits edits;
        CodeQueries::Snapshot source;
        QString symbol;
    };
    using ApplyRename = std::function<void(const Rename&, const Reply&)>;

    struct Hooks {
        CodeQueries::Hooks documents;
        Resolve projectPath;
        ApplyRename applyRename;
    };

    McpCodeTools(LspManager* lsp, FileIndex* index, CheckpointQueue* checkpoints, Hooks hooks, QObject* parent);

    static bool supports(const QString& name);
    void answer(const QString& name, const QJsonObject& arguments, const Reply& reply);
    CodeQueries* queries() { return &queries_; }

private:
    void answerProblems(const QStringList& paths, const QString& note, const Reply& reply);
    void answerChangedProblems(bool sinceReview, const Reply& reply);
    void answerPlaces(const QString& path, const QJsonObject& arguments, bool references, const Reply& reply);
    void answerSymbols(const QString& path, const Reply& reply);
    void answerRename(const QString& path, const QJsonObject& arguments, bool apply, const Reply& reply);

    CodeQueries queries_;
    CheckpointQueue* checkpoints_;
    Resolve projectPath_;
    ApplyRename applyRename_;
};

}  // namespace je
