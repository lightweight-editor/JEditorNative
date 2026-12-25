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
#include "ui/SharedDebug.h"
#include "ui/UsagePanel.h"

#include <QActionGroup>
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
#include <QToolButton>
#include <QtConcurrentRun>

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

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
constexpr char kAccessKey[] = "mcpAccess";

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
    addMcpAccessActions(menu);
    menu->addSeparator();
    addAction(menu, tr("Copy Client Configuration"), QKeySequence(), [this] {
        QApplication::clipboard()->setText(McpBridge::clientConfiguration());
        statusBar()->showMessage(tr("MCP client configuration copied. It needs to be added only once."), kStatusMs);
    });
    addAgentHookActions(menu);
    menu->addSeparator();
    mcpHttpAction_ = addAction(menu, tr("Serve over HTTP"), QKeySequence(), [] {});
    mcpHttpAction_->setCheckable(true);
    connect(mcpHttpAction_, &QAction::toggled, this, &MainWindow::serveMcpOverHttp);
    addAction(menu, tr("Copy HTTP Client Configuration"), QKeySequence(), [this] {
        if (!mcp_ || !mcp_->servesHttp()) {
            statusBar()->showMessage(tr("Turn on Serve over HTTP first"), kStatusMs);
            return;
        }
        QApplication::clipboard()->setText(mcp_->httpConfiguration());
        statusBar()->showMessage(tr("MCP client configuration copied. It includes this session's token."), kStatusMs);
    });
}

void MainWindow::addMcpAccessActions(QMenu* menu) {
    const std::array<std::pair<McpAccess, QString>, 4> levels{{
        {McpAccess::Off, tr("No Access")},
        {McpAccess::Read, tr("Read the Project")},
        {McpAccess::Run, tr("Read, Run Tests and Debug")},
        {McpAccess::Change, tr("Read, Run and Change Files")},
    }};
    menu->addSection(tr("AI clients may, in this project"));
    mcpAccessActions_ = new QActionGroup(menu);
    for (const auto& [level, text] : levels) {
        QAction* action = addAction(menu, text, QKeySequence(), [this, level = level] { setMcpAccess(level); });
        action->setCheckable(true);
        action->setData(static_cast<int>(level));
        mcpAccessActions_->addAction(action);
    }
    // createStatusBar 把它放進狀態列 / createStatusBar puts it in the status bar.
    mcpStatus_ = new QToolButton(this);
    mcpStatus_->setObjectName(QStringLiteral("McpStatus"));
    mcpStatus_->setAutoRaise(true);
    mcpStatus_->setPopupMode(QToolButton::InstantPopup);
    mcpStatus_->setMenu(menu);
}

McpAccess MainWindow::mcpAccess() const {
    return projectRoot_.isEmpty() ? McpAccess::Read
                                  : mcpAccessFromName(openSettings()->value(projectKey(projectRoot_, kAccessKey)).toString());
}

void MainWindow::setMcpAccess(McpAccess access) {
    if (!projectRoot_.isEmpty()) {
        openSettings()->setValue(projectKey(projectRoot_, kAccessKey), mcpAccessName(access));
    }
    updateMcpStatus();
}

void MainWindow::updateMcpStatus() {
    const McpAccess access = mcpAccess();
    if (mcp_) {
        mcp_->setAccess(access);
    }
    for (QAction* action : mcpAccessActions_->actions()) {
        action->setChecked(action->data().toInt() == static_cast<int>(access));
        action->setEnabled(!projectRoot_.isEmpty());
    }
    const int clients = mcp_ ? mcp_->clients() : 0;
    const bool http = mcp_ && mcp_->servesHttp();
    sharedDebug_->setClientAvailable((clients > 0 || http) && access >= McpAccess::Run);
    QString level = tr("AI: read");
    if (access != McpAccess::Read) {
        level = access == McpAccess::Off ? tr("AI: no access") : access == McpAccess::Run ? tr("AI: run") : tr("AI: change files");
    }
    // 沒有人連著、也只有預設權限時不佔狀態列 / With nobody connected and only the default level, it takes no room.
    mcpStatus_->setVisible(clients > 0 || http || access > McpAccess::Read);
    mcpStatus_->setText(level);
    mcpStatus_->setToolTip(tr("%n AI client(s) connected. Click to change what they may do.", nullptr, clients));
    mcpStatus_->setAccessibleName(level);
}

McpBridge* MainWindow::mcpBridge() {
    if (mcp_) {
        return mcp_;
    }
    mcp_ = new McpBridge([this](const QString& name, const QJsonObject& arguments, McpBridge::Reply reply) {
        // 最後的把關：輔助程式的清單可能比使用者剛改的權限舊
        // The final check: the helper's list can be older than a level the user has just changed.
        const McpAccess access = mcpAccess();
        if (mcpToolAccess(name).value_or(McpAccess::Change) > access) {
            reply(mcpTextResult(mcpRefusal(name, access), true));
            return;
        }
        answerMcpTool(name, arguments, std::move(reply));
    }, this);
    mcp_->setAccess(mcpAccess());
    connect(mcp_, &McpBridge::failed, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMs); });
    connect(mcp_, &McpBridge::stateChanged, this, [this, served = false]() mutable {
        const bool serves = mcp_->servesHttp();
        const QSignalBlocker blocker(mcpHttpAction_);
        mcpHttpAction_->setChecked(serves);
        if (serves && !std::exchange(served, serves)) {
            statusBar()->showMessage(tr("MCP server running. Use Copy HTTP Client Configuration to connect a client."), kStatusMs);
        }
        served = serves;
        updateMcpStatus();
    });
    return mcp_;
}

void MainWindow::serveMcpOverHttp(bool enabled) {
    if (!enabled) {
        mcpBridge()->stopHttp();
        return;
    }
    // 設定檔裡的連接埠可能被改壞：超出 1–65535 時用預設值，不讓轉型繞回別的埠
    // The port in the settings file may have been edited badly: outside 1–65535 the default is used,
    // instead of letting the conversion wrap round to another port.
    bool ok = false;
    const int stored = openSettings()->value(kPortKey, kDefaultPort).toInt(&ok);
    const bool valid = ok && stored > 0 && stored <= std::numeric_limits<quint16>::max();
    mcpBridge()->startHttp(static_cast<quint16>(valid ? stored : kDefaultPort));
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
    } else if (name == QLatin1String("get_review_comments")) {
        answerReviewComments(std::move(reply));
    } else if (name == QLatin1String("resolve_review_comment")) {
        resolveReviewComment(arguments, std::move(reply));
    } else if (name == QLatin1String("report_progress")) {
        recordAgentProgress(arguments, std::move(reply));
    } else if (!answerMcpCode(name, arguments, reply) && !answerMcpTests(name, arguments, reply) && !answerMcpDebug(name, arguments, reply)) {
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
