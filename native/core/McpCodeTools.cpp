#include "core/McpCodeTools.h"

#include "core/AgentTools.h"
#include "core/Checkpoints.h"
#include "core/LanguageServers.h"
#include "core/LspNavigation.h"
#include "core/McpProtocol.h"
#include "core/NavigationPreview.h"
#include "core/ProjectLayout.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrentRun>

#include <algorithm>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kMaxCheckedFiles = 100;
constexpr int kDefaultLimit = 200;
constexpr int kMaxLimit = 1000;
constexpr qsizetype kMaxLineChars = 300;
constexpr char kLastReview[] = "last_review";
constexpr char kStartedNote[] = "\n\nThe language server has only just started, so this may be incomplete. Ask again in a few seconds.";

QString severityName(DiagnosticSeverity severity) {
    switch (severity) {
        case DiagnosticSeverity::Error: return QStringLiteral("error");
        case DiagnosticSeverity::Warning: return QStringLiteral("warning");
        case DiagnosticSeverity::Information:
        case DiagnosticSeverity::Hint: break;
    }
    return QStringLiteral("info");
}

/// 專案內用相對路徑 / A path inside the project is shown relative to it.
QString shownPath(const QString& root, const QString& path) {
    return pathKey(path).startsWith(pathKey(root) + u'/') ? QDir(root).relativeFilePath(path) : path;
}

QString describeProblems(const QString& root, const QList<CodeQueries::Problems>& files) {
    QStringList lines;
    QStringList unfinished;
    for (const CodeQueries::Problems& file : files) {
        const QString path = shownPath(root, file.path);
        for (const Diagnostic& item : file.items) {
            // 提示只是給編輯器淡化顯示用的 / Hints exist only for the editor to fade text.
            if (item.severity != DiagnosticSeverity::Hint) {
                lines.append(QStringLiteral("%1:%2:%3: %4: %5%6").arg(path).arg(item.range.start.line + 1).arg(item.range.start.character + 1)
                                 .arg(severityName(item.severity), item.message, item.code.isEmpty() ? QString() : QStringLiteral(" [%1]").arg(item.code)));
            }
        }
        if (!file.unfinished.isEmpty()) {
            unfinished.append(QStringLiteral("%1: %2").arg(path, file.unfinished));
        }
    }
    QString text = QStringLiteral("%1 problems in %2 checked files.").arg(lines.size()).arg(files.size() - unfinished.size());
    if (!lines.isEmpty()) {
        text += QStringLiteral("\n\n") + lines.join(u'\n');
    }
    if (!unfinished.isEmpty()) {
        text += QStringLiteral("\n\nNo complete result for these files, so do not take them as free of problems:\n") + unfinished.join(u'\n');
    }
    return text;
}

struct ChangedFiles {
    QStringList paths;
    QString error;
    /// 有新檔案太大、太多或讀不到 / Some new files are too large, too many or unreadable.
    bool skipped = false;
};

/// 只在工作執行緒呼叫 / Worker only.
ChangedFiles changedSince(const CheckpointStore& store, const QString& storeError, bool lastReview) {
    ChangedFiles result{{}, storeError, false};
    if (!store.isValid()) {
        return result;
    }
    QString from = headTree(store);
    if (lastReview) {
        const QList<Checkpoint> points = checkpoints(store);
        const auto reviewed = std::find_if(points.cbegin(), points.cend(), [](const Checkpoint& point) { return point.kind == Checkpoint::Kind::Reviewed; });
        from = reviewed != points.cend() ? reviewed->tree : from;
    }
    const QString now = snapshotTree(store, &result.error, &result.skipped);
    if (now.isEmpty()) {
        return result;
    }
    for (const TreeChange& change : compareTrees(store, from, now, &result.error)) {
        if (change.kind != TreeChange::Kind::Deleted && !change.binary && !change.isLink() && !change.isSubmodule() && !languageIdForPath(change.path).isEmpty()) {
            result.paths.append(QDir::cleanPath(store.git.root + u'/' + change.path));
        }
    }
    return result;
}

/// 每個位置附上那一行的內容；同一個檔案只讀一次。只在工作執行緒呼叫。
/// Adds the line's text to every place and reads each file once. Worker only.
QString describePlaces(const QString& root, QList<LspLocation> places, const QHash<QString, QString>& buffers, int limit) {
    std::stable_sort(places.begin(), places.end(), [](const LspLocation& a, const LspLocation& b) { return a.path < b.path; });
    QStringList lines;
    const QString canonicalRoot = pathKey(root);
    QString openPath;
    QStringList content;
    for (const LspLocation& place : places.mid(0, limit)) {
        if (place.path != openPath) {
            openPath = place.path;
            const auto buffer = buffers.constFind(pathKey(place.path));
            if (buffer != buffers.cend()) {
                content = buffer->split(u'\n');
            } else {
                const QString canonical = QFileInfo(place.path).canonicalFilePath();
                content = isInFolder(pathKey(canonical), canonicalRoot) && QFileInfo(canonical).isFile()
                              ? navigationText(canonical, {}).split(u'\n') : QStringList();
            }
        }
        lines.append(QStringLiteral("%1:%2:%3: %4").arg(shownPath(root, place.path)).arg(place.range.start.line + 1).arg(place.range.start.character + 1)
                         .arg(content.value(place.range.start.line).trimmed().left(kMaxLineChars)));
    }
    if (places.size() > limit) {
        lines.append(QStringLiteral("… and %1 more").arg(places.size() - limit));
    }
    return lines.join(u'\n');
}

QJsonObject documentOf(const QString& path) {
    return {{"uri", pathToUri(path)}};
}

/// 代理知道的是行號和名稱，不是第幾欄 / An agent knows the line and the name, not the column.
CodeQueries::MakeParams atSymbol(const QString& path, const QJsonObject& arguments, const QJsonObject& more = {}) {
    return [=, line = arguments.value("line").toInt() - 1, symbol = arguments.value("symbol").toString()](const QString& text, QString* error) -> QJsonObject {
        const QStringList lines = text.split(u'\n');
        const int column = symbolColumn(lines.value(line), symbol);
        if (line < 0 || line >= lines.size() || column < 0) {
            *error = QStringLiteral("Line %1 does not contain \"%2\". It reads: %3").arg(line + 1).arg(symbol, lines.value(line).trimmed().left(kMaxLineChars));
            return {};
        }
        QJsonObject params{{"textDocument", documentOf(path)}, {"position", toJson(LspPosition{line, column})}};
        for (auto it = more.begin(); it != more.end(); ++it) {
            params.insert(it.key(), it.value());
        }
        return params;
    };
}

}  // namespace

McpCodeTools::McpCodeTools(LspManager* lsp, FileIndex* index, CheckpointQueue* checkpoints, Hooks hooks, QObject* parent)
    : QObject(parent), queries_(lsp, index, std::move(hooks.documents), this), checkpoints_(checkpoints),
      projectPath_(std::move(hooks.projectPath)) {}

bool McpCodeTools::supports(const QString& name) {
    static const QStringList tools{QStringLiteral("get_problems"), QStringLiteral("find_references"), QStringLiteral("go_to_definition"),
                                   QStringLiteral("get_symbols"), QStringLiteral("preview_rename"), QStringLiteral("rename_symbol")};
    return tools.contains(name);
}

void McpCodeTools::answer(const QString& name, const QJsonObject& arguments, const Reply& reply, const ApplyRename& apply) {
    const QString path = arguments.contains("path") ? projectPath_(arguments.value("path").toString()) : QString();
    if (queries_.root().isEmpty()) {
        reply(mcpTextResult(QStringLiteral("No project is open."), true));
    } else if (path.isEmpty() && (name != QLatin1String("get_problems") || arguments.contains("path"))) {
        reply(mcpTextResult(QStringLiteral("The path is outside the project."), true));
    } else if (name == QLatin1String("get_problems")) {
        path.isEmpty() ? answerChangedProblems(arguments.value("changed_since").toString() == QLatin1String(kLastReview), reply) : answerProblems({path}, {}, reply);
    } else if (name == QLatin1String("get_symbols")) {
        answerSymbols(path, reply);
    } else if (name == QLatin1String("preview_rename") || name == QLatin1String("rename_symbol")) {
        answerRename(path, arguments, name == QLatin1String("rename_symbol") ? apply : ApplyRename(), reply);
    } else {
        answerPlaces(path, arguments, name == QLatin1String("find_references"), reply);
    }
}

void McpCodeTools::answerProblems(const QStringList& paths, const QString& note, const Reply& reply) {
    queries_.problems(paths, [root = queries_.root(), note, reply](const QList<CodeQueries::Problems>& files) {
        reply(mcpTextResult(describeProblems(root, files) + note));
    });
}

void McpCodeTools::answerChangedProblems(bool sinceReview, const Reply& reply) {
    auto changed = std::make_shared<ChangedFiles>();
    checkpoints_->run(this, [changed, sinceReview](const CheckpointStore& store, const QString& error) { *changed = changedSince(store, error, sinceReview); },
                      [this, changed, reply] {
        // 倉庫可能比專案大 / The repository can be larger than the project.
        changed->paths.removeIf([this](const QString& path) { return projectPath_(path).isEmpty(); });
        QString note = changed->skipped ? QStringLiteral("\n\nSome new files were left out, because they are too large, too many or unreadable. Ask for them by path.") : QString();
        if (!changed->error.isEmpty()) {
            reply(mcpTextResult(changed->error, true));
        } else if (changed->paths.isEmpty()) {
            reply(mcpTextResult(QStringLiteral("No changed files to check.") + note));
        } else {
            const qsizetype more = changed->paths.size() - kMaxCheckedFiles;
            note += more > 0 ? QStringLiteral("\n\n%1 more changed files were not checked. Ask for them by path.").arg(more) : QString();
            answerProblems(changed->paths.mid(0, kMaxCheckedFiles), note, reply);
        }
    });
}

void McpCodeTools::answerPlaces(const QString& path, const QJsonObject& arguments, bool references, const Reply& reply) {
    const QJsonObject more = references ? QJsonObject{{"context", QJsonObject{{"includeDeclaration", true}}}} : QJsonObject();
    const int limit = std::clamp(arguments.value("limit").toInt(kDefaultLimit), 1, kMaxLimit);
    queries_.ask(path, references ? QStringLiteral("textDocument/references") : QStringLiteral("textDocument/definition"),
                 references ? QStringLiteral("referencesProvider") : QStringLiteral("definitionProvider"), atSymbol(path, arguments, more),
                 [this, references, limit, reply](const CodeQueries::Answer& answer) {
        if (!answer.error.isEmpty()) {
            reply(mcpTextResult(answer.error, true));
            return;
        }
        auto places = parseLocations(answer.result);
        const auto outside = places.removeIf([this](const LspLocation& item) { return projectPath_(item.path).isEmpty(); });
        QString note = references && answer.justStarted ? QString::fromLatin1(kStartedNote) : QString();
        if (outside > 0) {
            note += QStringLiteral("\n\nOmitted %1 locations outside the project.").arg(outside);
        }
        if (places.isEmpty()) {
            reply(mcpTextResult((references ? QStringLiteral("No references found.") : QStringLiteral("No definition found.")) + note));
            return;
        }
        auto* watcher = new QFutureWatcher<QString>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [watcher, note, reply] {
            watcher->deleteLater();
            reply(mcpTextResult(watcher->result() + note));
        });
        watcher->setFuture(QtConcurrent::run(&describePlaces, queries_.root(), places, queries_.buffers(), limit));
    });
}

void McpCodeTools::answerSymbols(const QString& path, const Reply& reply) {
    queries_.ask(path, QStringLiteral("textDocument/documentSymbol"), QStringLiteral("documentSymbolProvider"),
                 [path](const QString&, QString*) { return QJsonObject{{"textDocument", documentOf(path)}}; },
                 [reply](const CodeQueries::Answer& answer) {
        if (!answer.error.isEmpty()) {
            reply(mcpTextResult(answer.error, true));
            return;
        }
        QStringList lines;
        for (const SymbolEntry& symbol : parseDocumentSymbols(answer.result)) {
            lines.append(QStringLiteral("%1%2 %3 (line %4)").arg(QString(symbol.depth * 2, u' '), symbolKindName(symbol.kind), symbol.name).arg(symbol.position.line + 1));
        }
        reply(mcpTextResult(lines.isEmpty() ? QStringLiteral("The file has no symbols.") : lines.join(u'\n')));
    });
}

void McpCodeTools::answerRename(const QString& path, const QJsonObject& arguments, const ApplyRename& apply, const Reply& reply) {
    const QString newName = arguments.value("new_name").toString().trimmed();
    if (newName.isEmpty()) {
        reply(mcpTextResult(QStringLiteral("The new name is empty."), true));
        return;
    }
    queries_.ask(path, QStringLiteral("textDocument/rename"), QStringLiteral("renameProvider"), atSymbol(path, arguments, {{"newName", newName}}),
                 [this, apply, symbol = arguments.value("symbol").toString(), reply](const CodeQueries::Answer& answer) {
        const WorkspaceEdits edits = answer.error.isEmpty() ? checkedWorkspaceEdit(answer.result) : WorkspaceEdits();
        if (edits.isEmpty()) {
            reply(mcpTextResult(answer.error.isEmpty() ? QStringLiteral("The language server found nothing that it can rename there.") : answer.error, true));
            return;
        }
        QList<LspLocation> places;
        for (auto file = edits.cbegin(); file != edits.cend(); ++file) {
            const auto resolved = projectPath_(file.key());
            if (resolved.isEmpty() || pathKey(resolved) != pathKey(file.key()) || !agentMayWrite(queries_.root(), file.key())) {
                reply(mcpTextResult(QStringLiteral("The rename would change a file outside the project or a hidden file."), true));
                return;
            }
            for (const LspTextEdit& edit : file.value()) {
                places.append({file.key(), edit.range});
            }
        }
        if (apply) {
            apply({edits, answer.source, symbol.section(u'.', -1)}, reply);
            return;
        }
        const QString note = answer.justStarted ? QString::fromLatin1(kStartedNote) : QString();
        auto* watcher = new QFutureWatcher<QString>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [watcher, note, reply, count = places.size(), files = edits.size()] {
            watcher->deleteLater();
            reply(mcpTextResult(QStringLiteral("%1 places in %2 files would change:\n\n%3").arg(count).arg(files).arg(watcher->result()) + note));
        });
        watcher->setFuture(QtConcurrent::run(&describePlaces, queries_.root(), places, queries_.buffers(), kMaxLimit));
    });
}

}  // namespace je
