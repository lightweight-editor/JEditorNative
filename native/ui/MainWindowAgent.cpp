// MainWindow 的 AI 代理模式：讀取工具交給 MCP 的實作，編輯工具一律先給使用者看過再套用到編輯器。
// The AI agent mode part of MainWindow: reading tools reuse the MCP handlers, and every edit is shown to the user
// before it is applied in the editor.

#include "ui/MainWindow.h"

#include "core/AgentTools.h"
#include "core/LspTypes.h"
#include "syntax/DocumentMirror.h"
#include "ui/AssistantPanel.h"
#include "ui/CodeEditor.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr int kPreviewLines = 400;

QString diffPreview(const QString& removed, const QString& added) {
    QStringList lines;
    if (!removed.isEmpty()) {
        for (const QString& line : removed.split(u'\n').mid(0, kPreviewLines)) {
            lines.append(QStringLiteral("- ") + line);
        }
    }
    for (const QString& line : added.split(u'\n').mid(0, kPreviewLines)) {
        lines.append(QStringLiteral("+ ") + line);
    }
    return lines.join(u'\n');
}

// 隱藏的路徑（.git、.venv…）不讓代理改：例如 .git/hooks 裡的檔案會被執行
// Hidden paths (.git, .venv…) are off limits to the agent: files in .git/hooks, for example, get executed.
bool agentMayWrite(const QString& root, const QString& path) {
    const QString relative = QDir(root).relativeFilePath(path);
    const QStringList parts = relative.split(u'/');
    if (relative.startsWith(QStringLiteral("..")) || std::any_of(parts.cbegin(), parts.cend(), [](const QString& part) {
            return part.isEmpty() || part.startsWith(u'.');
        })) {
        return false;
    }
    // 最近一層已存在的資料夾不能經由連結跑到專案外 / The nearest existing folder must not lead outside through a link.
    QString folder = QFileInfo(path).absolutePath();
    while (!QFileInfo::exists(folder) && folder.size() > root.size()) {
        folder = QFileInfo(folder).absolutePath();
    }
    const QString real = QFileInfo(folder).canonicalFilePath();
    return pathKey(real) == pathKey(QFileInfo(root).canonicalFilePath())
           || pathKey(real).startsWith(pathKey(QFileInfo(root).canonicalFilePath()) + u'/');
}

}  // namespace

bool MainWindow::approveAgentEdit(const QString& title, const QString& preview) {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("agentEditApproval"));
    dialog.setWindowTitle(tr("Review Claude's Change"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(title, &dialog));
    auto* text = new QPlainTextEdit(preview, &dialog);
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    layout->addWidget(text, 1);
    auto* buttons = new QDialogButtonBox(&dialog);
    buttons->addButton(tr("Apply"), QDialogButtonBox::AcceptRole);
    buttons->addButton(tr("Reject"), QDialogButtonBox::RejectRole)->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(dialog.fontMetrics().averageCharWidth() * 100, dialog.fontMetrics().lineSpacing() * 30);
    return dialog.exec() == QDialog::Accepted;
}

void MainWindow::runAgentTool(const QString& name, const QJsonObject& input, std::function<void(const QString&, bool)> done) {
    if (!agentToolEdits(name)) {
        answerMcpTool(name, input, [done](const QJsonObject& result) {
            QStringList texts;
            for (const QJsonValue& part : result.value("content").toArray()) {
                texts.append(part.toObject().value("text").toString());
            }
            done(texts.join(u'\n'), result.value("isError").toBool());
        });
        return;
    }
    const QString path = mcpProjectPath(input.value("path").toString());
    if (path.isEmpty() || !agentMayWrite(projectRoot_, path)) {
        done(QStringLiteral("The path must be inside the project and not hidden."), true);
        return;
    }
    if (name == QLatin1String(kAgentEditTool)) {
        editForAgent(path, input, std::move(done));
    } else {
        createForAgent(path, input.value("content").toString(), std::move(done));
    }
}

void MainWindow::editForAgent(const QString& path, const QJsonObject& input, std::function<void(const QString&, bool)> done) {
    if (!QFileInfo(path).isFile()) {
        done(QStringLiteral("The file does not exist; use create_file for new files."), true);
        return;
    }
    CodeEditor* editor = openFile(path);
    if (!editor || editor->isLoading() || editor->isReadOnly()) {
        done(QStringLiteral("The file cannot be edited in the editor right now."), true);
        return;
    }
    const QString oldText = input.value("old_text").toString();
    const QString newText = input.value("new_text").toString();
    QString error;
    if (!applyAgentEdit(editor->mirror()->text(), oldText, newText, &error)) {
        done(error, true);
        return;
    }
    if (!approveAgentEdit(tr("Claude wants to change %1:").arg(QDir(projectRoot_).relativeFilePath(path)), diffPreview(oldText, newText))) {
        done(QStringLiteral("The user declined this edit."), true);
        return;
    }
    // 套用前再找一次：對話框開著時檔案可能被改過 / Find it again: the file may have changed while the dialog was open.
    const qsizetype at = editor->mirror()->text().indexOf(oldText);
    if (at < 0 || !applyAgentEdit(editor->mirror()->text(), oldText, newText, &error)) {
        done(QStringLiteral("The file changed before the edit could be applied."), true);
        return;
    }
    QTextCursor cursor(editor->document());
    cursor.setPosition(static_cast<int>(at));
    cursor.setPosition(static_cast<int>(at + oldText.size()), QTextCursor::KeepAnchor);
    cursor.insertText(newText);
    editor->setTextCursor(cursor);
    done(QStringLiteral("Edited %1. The change is in the editor, not saved yet.").arg(path), false);
}

void MainWindow::createForAgent(const QString& path, const QString& content, std::function<void(const QString&, bool)> done) {
    if (QFileInfo::exists(path)) {
        done(QStringLiteral("The file already exists; use edit_file to change it."), true);
        return;
    }
    if (!approveAgentEdit(tr("Claude wants to create %1:").arg(QDir(projectRoot_).relativeFilePath(path)), diffPreview({}, content))) {
        done(QStringLiteral("The user declined creating this file."), true);
        return;
    }
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, path, done = std::move(done)] {
        watcher->deleteLater();
        const QString error = watcher->result();
        if (!error.isEmpty()) {
            done(error, true);
            return;
        }
        openFile(path);
        done(QStringLiteral("Created %1.").arg(path), false);
    });
    watcher->setFuture(QtConcurrent::run([path, content]() -> QString {
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
            return QStringLiteral("Could not create the folder.");
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(content.toUtf8()) < 0 || !file.commit()) {
            return file.errorString();
        }
        return {};
    }));
}

}  // namespace je
