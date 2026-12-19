// MainWindow 的 MCP 伺服器：讓 AI 用戶端讀取目前專案與編輯器狀態，以及在編輯器開檔。
// The MCP server part of MainWindow: lets AI clients read the open project and editor state, and open files.

#include "ui/MainWindow.h"

#include "core/FileIndex.h"
#include "core/LspTypes.h"
#include "core/McpProtocol.h"
#include "core/NavigationPreview.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/McpBridge.h"
#include "ui/UsagePanel.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QFutureWatcher>
#include <QMenu>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTextCursor>
#include <QtConcurrentRun>

#include <algorithm>
#include <limits>

namespace je {

namespace {

constexpr int kStatusMs = 8000;
constexpr int kDefaultPort = 64342;
constexpr int kDefaultLimit = 200;
constexpr int kMaxLimit = 1000;
constexpr qsizetype kMaxFileChars = 1024 * 1024;
constexpr qsizetype kMaxSelectionChars = 64 * 1024;
constexpr qsizetype kMaxLineChars = 300;
constexpr char kPortKey[] = "mcp/port";

int limitOf(const QJsonObject& arguments) {
    return std::clamp(arguments.value("limit").toInt(kDefaultLimit), 1, kMaxLimit);
}

// 只在工作執行緒呼叫：逐檔找含有 query 的行 / Worker only: find the lines that contain the query, file by file.
QString searchProject(const QString& root, const QStringList& files, const QHash<QString, QString>& buffers, const QString& query,
                      int limit) {
    QStringList hits;
    const QDir base(root);
    for (const QString& relative : files) {
        const QString text = navigationText(base.filePath(relative), buffers);
        if (text.size() > kMaxFileChars || !text.contains(query, Qt::CaseInsensitive)) {
            continue;
        }
        const QStringList lines = text.split(u'\n');
        for (qsizetype i = 0; i < lines.size() && hits.size() < limit; ++i) {
            if (lines[i].contains(query, Qt::CaseInsensitive)) {
                hits.append(QStringLiteral("%1:%2: %3").arg(relative).arg(i + 1).arg(lines[i].trimmed().left(kMaxLineChars)));
            }
        }
        if (hits.size() >= limit) {
            break;
        }
    }
    return hits.isEmpty() ? QStringLiteral("No matches.") : hits.join(u'\n');
}

}  // namespace

void MainWindow::addMcpActions(QMenu* tools) {
    QMenu* menu = tools->addMenu(tr("MCP Server"));
    QAction* run = addAction(menu, tr("Run MCP Server"), QKeySequence(), [] {});
    run->setCheckable(true);
    addAction(menu, tr("Copy Client Configuration"), QKeySequence(), [this] {
        if (!mcp_ || !mcp_->running()) {
            statusBar()->showMessage(tr("Start the MCP server first"), kStatusMs);
            return;
        }
        QApplication::clipboard()->setText(mcp_->clientConfiguration());
        statusBar()->showMessage(tr("MCP client configuration copied. It includes this session's token."), kStatusMs);
    });
    connect(run, &QAction::toggled, this, [this, run](bool enabled) {
        if (!mcp_) {
            mcp_ = new McpBridge([this](const QString& name, const QJsonObject& arguments, McpBridge::Reply reply) {
                answerMcpTool(name, arguments, std::move(reply));
            }, this);
            connect(mcp_, &McpBridge::failed, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMs); });
            connect(mcp_, &McpBridge::stateChanged, this, [this, run] {
                const QSignalBlocker blocker(run);
                run->setChecked(mcp_->running());
                if (mcp_->running()) {
                    statusBar()->showMessage(tr("MCP server running. Use Copy Client Configuration to connect a client."), kStatusMs);
                }
            });
        }
        if (enabled) {
            // 設定檔裡的連接埠可能被改壞：超出 1–65535 時用預設值，不讓轉型繞回別的埠
            // The port in the settings file may have been edited badly: outside 1–65535 the default is used,
            // instead of letting the conversion wrap round to another port.
            bool ok = false;
            const int stored = openSettings()->value(kPortKey, kDefaultPort).toInt(&ok);
            const bool valid = ok && stored > 0 && stored <= std::numeric_limits<quint16>::max();
            mcp_->start(static_cast<quint16>(valid ? stored : kDefaultPort));
        } else {
            mcp_->stop();
        }
    });
}

// 只接受專案內的路徑：相對路徑以專案根目錄為準 / Only paths inside the project; relative ones start at the project root.
QString MainWindow::mcpProjectPath(const QString& input) const {
    if (projectRoot_.isEmpty() || input.isEmpty()) {
        return {};
    }
    const QString path = QDir::cleanPath(QDir::isAbsolutePath(input) ? input : QDir(projectRoot_).filePath(input));
    return pathKey(path).startsWith(pathKey(projectRoot_) + u'/') ? path : QString();
}

void MainWindow::answerMcpTool(const QString& name, const QJsonObject& arguments, std::function<void(const QJsonObject&)> reply) {
    if (name == QLatin1String("get_open_files")) {
        QStringList lines;
        for (CodeEditor* editor : editors()) {
            if (!editor->filePath().isEmpty()) {
                lines.append((editor == currentEditor() ? QStringLiteral("* ") : QStringLiteral("  ")) + editor->filePath());
            }
        }
        reply(mcpTextResult(lines.isEmpty() ? QStringLiteral("No files are open.") : lines.join(u'\n')));
    } else if (name == QLatin1String("get_current_editor")) {
        CodeEditor* editor = currentEditor();
        if (!editor) {
            reply(mcpTextResult(QStringLiteral("No editor is active."), true));
            return;
        }
        const QTextCursor cursor = editor->textCursor();
        const QJsonObject state{{"path", editor->filePath()},
                                {"line", cursor.blockNumber() + 1},
                                {"column", cursor.positionInBlock() + 1},
                                {"selection", cursor.selectedText().replace(QChar::ParagraphSeparator, u'\n').left(kMaxSelectionChars)}};
        reply(mcpTextResult(QString::fromUtf8(QJsonDocument(state).toJson(QJsonDocument::Indented))));
    } else if (name == QLatin1String("open_file")) {
        const QString path = mcpProjectPath(arguments.value("path").toString());
        CodeEditor* editor = path.isEmpty() ? nullptr : openFile(path);
        if (editor && arguments.value("line").toInt() > 0) {
            editor->goTo({arguments.value("line").toInt() - 1, 0});
        }
        reply(editor ? mcpTextResult(QStringLiteral("Opened ") + path)
                     : mcpTextResult(QStringLiteral("The path is outside the project or cannot be opened."), true));
    } else {
        answerMcpQuery(name, arguments, std::move(reply));
    }
}

// 需要讀檔的工具在工作執行緒執行 / Tools that read files run on a worker.
void MainWindow::answerMcpQuery(const QString& name, const QJsonObject& arguments, std::function<void(const QJsonObject&)> reply) {
    if (projectRoot_.isEmpty()) {
        reply(mcpTextResult(QStringLiteral("No project is open."), true));
        return;
    }
    const auto buffers = usageBuffers(editors());
    const QStringList files = fileIndex_->isReady() ? fileIndex_->files() : QStringList();
    const int limit = limitOf(arguments);
    std::function<QJsonObject()> work;
    if (name == QLatin1String("read_file")) {
        const QString path = mcpProjectPath(arguments.value("path").toString());
        work = [path, buffers] {
            const QString text = path.isEmpty() ? QString() : navigationText(path, buffers);
            if (path.isEmpty() || (text.isEmpty() && !QFileInfo(path).isFile())) {
                return mcpTextResult(QStringLiteral("The path is outside the project or is not a readable file."), true);
            }
            return text.size() > kMaxFileChars ? mcpTextResult(QStringLiteral("The file is larger than 1 MiB."), true) : mcpTextResult(text);
        };
    } else if (name == QLatin1String("list_files")) {
        work = [files, filter = arguments.value("filter").toString(), limit] {
            QStringList matches;
            for (const QString& file : files) {
                if (matches.size() < limit && file.contains(filter, Qt::CaseInsensitive)) {
                    matches.append(file);
                }
            }
            return mcpTextResult(matches.isEmpty() ? QStringLiteral("No files match.") : matches.join(u'\n'));
        };
    } else {
        work = [root = projectRoot_, files, buffers, query = arguments.value("query").toString(), limit] {
            return query.isEmpty() ? mcpTextResult(QStringLiteral("The query is empty."), true)
                                   : mcpTextResult(searchProject(root, files, buffers, query, limit));
        };
    }
    auto* watcher = new QFutureWatcher<QJsonObject>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, reply = std::move(reply)] {
        watcher->deleteLater();
        reply(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

}  // namespace je
