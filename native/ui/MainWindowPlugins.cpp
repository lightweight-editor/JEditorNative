// MainWindow 的外掛部分：外掛指令、外掛排版程式、新檔範本與 EditorConfig。
// The plugin part of MainWindow: plugin commands, plugin formatters, file templates and EditorConfig.

#include "core/BackgroundTasks.h"
#include "core/EditorConfig.h"
#include "core/FileIndex.h"
#include "core/PluginExecution.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/LspManager.h"
#include "ui/MainWindow.h"
#include "ui/PluginCommands.h"
#include "ui/PluginSettingsPages.h"
#include "ui/ProjectView.h"
#include "ui/PythonDiscovery.h"
#include "ui/RunPanel.h"
#include "ui/TerminalPanel.h"

#include <QApplicationStatic>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QStatusBar>
#include <QTextCursor>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kReportDelayMs = 250;

namespace {

// 隨 QApplication 一起銷毀，不是在行程結束時：那時工作執行緒已被系統終止，解構會永遠等下去。
// Destroyed with QApplication rather than at process exit, when Windows has already ended the worker
// threads and the destructor would wait for them forever.
struct ConfigPool final : QThreadPool {
    ConfigPool() { setMaxThreadCount(2); }
};

Q_APPLICATION_STATIC(ConfigPool, configReadersInstance)

}  // namespace

QThreadPool* configReaders() {
    return configReadersInstance();
}

class ConfigLoad final : public QFutureWatcher<EditorConfigRules> {
public:
    explicit ConfigLoad(CodeEditor* editor)
        : QFutureWatcher(editor), editor_(editor), path_(editor->filePath()), cancel_(std::make_shared<std::atomic_bool>(false)) {
        opened_ = {editor_->textRevision(), editor_->encodingName(), editor_->lineSeparator()};
        connect(this, &QFutureWatcherBase::finished, this, [this] {
            if (task_) {
                BackgroundTasks::instance().finish(*task_);
            }
            apply(future().takeResult());
        });
        QTimer::singleShot(kReportDelayMs, this, [this] {
            if (!isFinished()) {
                task_ = BackgroundTasks::instance().start(this, QObject::tr("Reading EditorConfig…"),
                                                          [token = cancel_] { token->store(true); });
            }
        });
        setFuture(QtConcurrent::run(configReaders(), [path = path_, token = cancel_] {
            return readEditorConfig(path, token.get());
        }));
    }

    ~ConfigLoad() override { cancel_->store(true); }

private:
    struct Format {
        int revision;
        QString encoding;
        QString separator;
    };

    void apply(EditorConfigRules rules) {
        deleteLater();
        if (cancel_->load() || path_ != editor_->filePath()) {
            return;
        }
        // 讀取期間若已輸入、轉碼或存檔，不重新解碼，也不取代手動選的換行。
        // Late discovery must not reopen a file or override an encoding or separator the user just selected.
        if (editor_->textRevision() != opened_.revision || editor_->document()->isModified() || editor_->isSaving()
            || editor_->encodingName() != opened_.encoding || editor_->lineSeparator() != opened_.separator) {
            rules.encoding.clear();
            rules.lineSeparator.clear();
        }
        if (!rules.isEmpty()) {
            editor_->applyEditorConfig(rules);
        }
    }

    CodeEditor* editor_;
    QString path_;
    std::shared_ptr<std::atomic_bool> cancel_;
    std::optional<BackgroundTasks::Id> task_;
    Format opened_;
};

}  // namespace

void MainWindow::createPluginCommands() {
    PluginCommandManager::Hooks hooks;
    hooks.currentEditor = [this] { return currentEditor(); };
    hooks.projectRoot = [this] { return projectRoot_; };
    hooks.discoveredPython = [] { return PythonDiscovery::instance().interpreters().value(0); };
    hooks.runInPanel = [this](const QString& title, const RunCommand& command) {
        showBottomPanel(run_);
        run_->run(title, command);
    };
    hooks.runInTerminal = [this](const QStringList& command, const QString& directory, const QProcessEnvironment& environment,
                                 const QString& title) {
        showBottomPanel(terminal_);
        terminal_->openCommand(command, directory, environment, title);
    };
    hooks.log = [this](const QString& text) { appendLog(text); };
    hooks.status = [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); };
    hooks.openFileAt = [this](const QString& path, int caret) {
        if (CodeEditor* editor = openFile(path)) {
            QTextCursor cursor = editor->textCursor();
            cursor.setPosition(std::min(caret, editor->document()->characterCount() - 1));
            editor->setTextCursor(cursor);
        }
    };
    pluginCommands_ = new PluginCommandManager(this, std::move(hooks));
    pluginCommands_->rebuild();
    connect(fileIndex_, &FileIndex::ready, pluginCommands_, &PluginCommandManager::refreshProjectMarkers);
    projectTree_->setMenuExtender([this](QMenu* menu, const QString& path) { pluginCommands_->extendProjectMenu(menu, path); });
    connect(&PluginEvents::instance(), &PluginEvents::pluginsChanged, this, &MainWindow::onPluginsChanged);
}

void MainWindow::onPluginsChanged(bool languagesChanged) {
    pluginCommands_->rebuild();
    applyKeymap();
    if (languagesChanged
        && QMessageBox::question(this, tr("Plugins"),
                                 tr("The plugins add or remove languages. Restart the language servers now?"))
               == QMessageBox::Yes) {
        lsp_->restartAll();
        for (CodeEditor* editor : editors()) {
            lsp_->clientFor(editor->languageId());
            lsp_->linterFor(editor->languageId());
        }
    }
}

void MainWindow::reformatCode() {
    CodeEditor* editor = currentEditor();
    EditorLsp* lsp = currentLsp();
    if (editor == nullptr) {
        return;
    }
    // 每個語言的選擇：自動（有適用的外掛排版程式就用，否則語言伺服器）、server、ruff 或指定外掛
    // Each language's choice: automatic (an applicable plugin formatter, else the language server),
    // server, ruff, or a named plugin.
    const QString choice =
        openSettings()->value(QLatin1StringView(PluginsSettingsPage::kFormatterPrefix) + editor->languageId()).toString();
    if (choice.startsWith(QStringLiteral("plugin:"))) {
        if (!pluginCommands_->formatWithPlugin(editor, choice.mid(QStringLiteral("plugin:").size()))) {
            statusBar()->showMessage(tr("The chosen plugin formatter does not apply to this file"), kStatusMessageMs);
        }
        return;
    }
    if (lsp != nullptr && editor->languageId() == QLatin1String("python") && pythonFormatterTools().contains(choice)) {
        lsp->formatWithTool(choice);
        return;
    }
    const auto fallback = [server = QPointer<EditorLsp>(lsp)] {
        if (server) {
            server->format();
        }
    };
    if (choice.isEmpty() && pluginCommands_->formatWithPlugin(editor, QString(), fallback)) {
        return;
    }
    if (lsp != nullptr) {
        lsp->format();
    }
}

void MainWindow::applyEditorConfig(CodeEditor* editor) {
    // 大檔案由讀取工作在解碼前套用同一份規則。
    // The large-file reader already resolves the rules before decoding.
    if (!editor->isLargeFile()) {
        new ConfigLoad(editor);
    }
}

}  // namespace je
