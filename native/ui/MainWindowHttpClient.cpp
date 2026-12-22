// MainWindow 的 HTTP Client：Tools › HTTP Client 的兩個動作、.http 檔上方的環境橫幅與 HTTP Client 工具視窗。
// MainWindow's HTTP Client: the two Tools › HTTP Client actions, the environment banner above .http files and the HTTP
// Client tool window.

#include "ui/MainWindow.h"

#include "core/BackgroundTasks.h"
#include "core/FileSave.h"
#include "core/ScratchFiles.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/EditorSplit.h"
#include "ui/HttpClient.h"
#include "ui/HttpClientPanel.h"
#include "ui/ToolWindows.h"

#include <QDir>
#include <QFutureWatcher>
#include <QMenu>
#include <QStatusBar>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <atomic>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
// 新請求檔的範例，和 PyCharm 的新 HTTP 請求一樣先放一個 GET / The new request file's example: a GET, as in PyCharm.
constexpr char kRequestTemplate[] = "### Example: put the caret on the request line and press Ctrl+Enter\n"
                                    "GET https://example.com\n"
                                    "Accept: text/html\n"
                                    "\n"
                                    "###\n";

ScratchCreation createRequestScratch(const QString& folder, const std::atomic_bool& cancel) {
    ScratchCreation created = createScratch(folder, QStringLiteral("http"), cancel);
    if (!created.path.isEmpty() && !cancel.load()) {
        created.error = writeFileReplacing(created.path, QByteArray(kRequestTemplate));
    }
    return created;
}

// Tools › Create Request in HTTP Client：在 scratch 資料夾建一個 .http 檔並開啟（檔案 I/O 在工作執行緒）
// Tools › Create Request in HTTP Client: a new .http file in the scratch folder, opened (file I/O on a worker).
void createRequestFile(MainWindow* window) {
    const auto token = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<ScratchCreation>(window);
    QObject::connect(watcher, &QObject::destroyed, [token] { token->store(true); });
    BackgroundTasks::instance().watch(watcher, MainWindow::tr("Creating scratch file…"), [token] { token->store(true); });
    QObject::connect(watcher, &QFutureWatcherBase::finished, window, [window, token, watcher] {
        watcher->deleteLater();
        const ScratchCreation result = watcher->future().takeResult();
        if (token->load()) {
            return;
        }
        if (!result.path.isEmpty()) {
            window->openFile(result.path);
        }
        if (!result.error.isEmpty()) {
            window->statusBar()->showMessage(result.error, kStatusMs);
        }
    });
    watcher->setFuture(QtConcurrent::run([folder = QDir(configDirectory()).filePath(QStringLiteral("scratches")), token] {
        return createRequestScratch(folder, *token);
    }));
}

}  // namespace

void MainWindow::addHttpClientActions(QMenu* tools) {
    HttpClient::Hooks hooks;
    hooks.projectRoot = [this] { return projectRoot_; };
    hooks.currentEditor = [this] { return currentEditor(); };
    hooks.showPanel = [this] {
        // 第一次執行或查看紀錄時才建立 / Created on the first run or history request.
        auto* panel = findChild<HttpClientPanel*>();
        if (panel == nullptr) {
            panel = new HttpClientPanel(bottomTabs_);
            toolWindows_->addPanel(QStringLiteral("http"), panel, tr("HTTP Client"));
        }
        showBottomPanel(panel);
        return panel;
    };
    hooks.openFile = [this](const QString& path) { openFile(path); };
    hooks.status = [this](const QString& text) { statusBar()->showMessage(text, kStatusMs); };
    auto* client = new HttpClient(std::move(hooks), centralWidget(), this);
    if (auto* central = qobject_cast<QVBoxLayout*>(centralWidget()->layout())) {
        central->insertWidget(0, client->banner());
    }
    // 以視窗為接收者：視窗解構時先切斷這些連線 / The window is the receiver, so its destructor cuts these first.
    const auto follow = [client] { client->editorChanged(); };
    connect(tabs_, &QTabWidget::currentChanged, this, follow);
    if (split_ != nullptr) {
        connect(split_, &EditorSplitGroups::activeChanged, this, follow);
    }
    client->editorChanged();
    // PyCharm 的 Tools › HTTP Client 這兩個動作沒有預設快捷鍵 / PyCharm gives these two no default shortcut.
    addAction(tools, tr("Create Request in HTTP Client"), QKeySequence(), [this] { createRequestFile(this); });
    addAction(tools, tr("Show HTTP Requests History"), QKeySequence(), [client] { client->showHistory(); });
}

}  // namespace je
