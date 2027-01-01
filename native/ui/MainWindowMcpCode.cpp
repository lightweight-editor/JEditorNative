#include "ui/MainWindow.h"

#include "core/Checkpoints.h"
#include "core/McpCodeTools.h"
#include "core/McpProtocol.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/UsagePanel.h"

#include <QDir>
#include <QTextDocument>

#include <utility>

namespace je {

McpCodeTools* MainWindow::mcpCodeTools() {
    if (mcpCode_ == nullptr) {
        McpCodeTools::Hooks hooks;
        hooks.documents.resendText = [this](const QString& path, LspClient* client) {
            const auto* editor = editorForPath(path);
            auto* session = editor ? editor->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
            return session ? session->resendText(client) : 0;
        };
        hooks.documents.buffers = [this] { return usageBuffers(editors()); };
        hooks.projectPath = [this](const QString& path) { return mcpProjectPath(path); };
        hooks.applyRename = [this](const McpCodeTools::Rename& rename, const McpReply& reply) {
            applyMcpRename(rename.edits, reply);
        };
        mcpCode_ = new McpCodeTools(lsp_, fileIndex_, checkpoints_, std::move(hooks), this);
    }
    return mcpCode_;
}

CodeQueries* MainWindow::codeQueries() {
    return mcpCodeTools()->queries();
}

bool MainWindow::answerMcpCode(const QString& name, const QJsonObject& arguments, const McpReply& reply) {
    if (!McpCodeTools::supports(name)) {
        return false;
    }
    mcpCodeTools()->answer(name, arguments, reply);
    return true;
}

void MainWindow::applyMcpRename(const WorkspaceEdits& edits, const McpReply& reply) {
    // 沒有未儲存內容的分頁改完就存檔，代理在磁碟上才看得到；使用者還沒存的內容不替他存
    // Tabs without unsaved work are saved afterwards, so that the agent sees the change on disk. Unsaved work of the user is left unsaved.
    QList<QPointer<CodeEditor>> clean;
    QList<QPointer<CodeEditor>> open;
    QStringList unsaved;
    for (auto file = edits.cbegin(); file != edits.cend(); ++file) {
        if (CodeEditor* editor = editorForPath(file.key())) {
            open.append(editor);
            editor->document()->isModified() ? unsaved.append(QDir(projectRoot_).relativeFilePath(file.key())) : clean.append(editor);
        }
    }
    checkpoints_->take(Checkpoint::Kind::Automatic, {}, this, [this, edits, clean, open, unsaved, reply](const std::optional<Checkpoint>&, const QString&) {
        for (const QPointer<CodeEditor>& editor : open) {
            if (editor) {
                editor->beginOthersChange();
            }
        }
        startWorkspaceEdit(edits, [this, clean, open, unsaved, count = edits.size(), reply](bool complete) {
            for (const QPointer<CodeEditor>& editor : open) {
                if (editor) {
                    editor->endOthersChange();
                }
            }
            QList<CodeEditor*> targets;
            for (const QPointer<CodeEditor>& editor : clean) {
                if (editor) {
                    targets.append(editor);
                }
            }
            QString text = QStringLiteral("Changed %1 files.").arg(count);
            if (!complete) {
                text = QStringLiteral("Some files could not be changed. The editor's log lists them.");
            }
            if (!unsaved.isEmpty()) {
                text += QStringLiteral(" These have unsaved work of the user, so the change is only in the editor: ") + unsaved.join(QStringLiteral(", "));
            }
            const auto answer = [reply, text, complete] { reply(mcpTextResult(text, !complete)); };
            if (saveEditors(targets, answer)) {
                answer();
            }
        });
    });
}

}  // namespace je
