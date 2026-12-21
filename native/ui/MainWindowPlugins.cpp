// MainWindow 的外掛部分：外掛指令、外掛排版程式、新檔範本與 EditorConfig。
// The plugin part of MainWindow: plugin commands, plugin formatters, file templates and EditorConfig.

#include "core/BackgroundTasks.h"
#include "core/EditorConfig.h"
#include "core/FileIndex.h"
#include "core/PluginExecution.h"
#include "core/PluginRegistry.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"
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

#include <QFutureWatcher>
#include <QMessageBox>
#include <QPointer>
#include <QStatusBar>
#include <QTextCursor>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

// 存檔前的排版最多等這麼久，比語言伺服器排版的逾時（30 秒）長一點；之後無論如何都存檔。
// How long a save waits for its formatting, a little longer than the server formatting timeout (30 s); the
// file is saved afterwards in any case.
constexpr int kFormatBeforeSaveMs = 35000;

/// 一次「排版後存檔」：排版結束（任何結果）或等太久時存檔一次，然後自行刪除。
/// One "format, then save": saves once when the formatting ends, whatever the outcome, or after the time limit,
/// then deletes itself.
class FormatThenSave final : public QObject {
public:
    FormatThenSave(EditorLsp* lsp, std::function<void()> save) : QObject(lsp), save_(std::move(save)) {
        // 排隊連線：結束訊號可能在套用排版結果的途中發出，要等文件改完才存
        // Queued: the signal can come while the formatted text is being applied, and the save waits for that.
        connect(lsp, &EditorLsp::formattingFinished, this, &FormatThenSave::finish, Qt::QueuedConnection);
        QTimer::singleShot(kFormatBeforeSaveMs, this, &FormatThenSave::finish);
    }

private:
    void finish() {
        if (std::exchange(done_, true)) {
            return;
        }
        save_();
        deleteLater();
    }

    std::function<void()> save_;
    bool done_ = false;
};

}  // namespace

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kReportDelayMs = 250;

// 永不解構，QApplication 結束時清空並短暫等待（見 core/WorkerPools）
// Never destroyed; drained briefly when QApplication ends (see core/WorkerPools).
QThreadPool* configReaders() {
    static QThreadPool* const pool = createWorkerPool(2);
    return pool;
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
    hooks.extendEditorMenu = [this](QMenu* menu, CodeEditor* editor) { extendEditorContextMenu(menu, editor); };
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

void MainWindow::saveWithActions(CodeEditor* editor) {
    if (editor == nullptr) {
        return;
    }
    EditorLsp* lsp = editor->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly);
    const bool wanted =
        openSettings()->value(QLatin1StringView(settings_keys::kEditorReformatOnSave), settings_defaults::kReformatOnSave).toBool();
    if (!wanted || lsp == nullptr || !editor->document()->isModified() || editor->filePath().isEmpty() || editor->isLargeFile()
        || editor->isReadOnly() || editor->isSaving()) {
        saveEditor(editor);
        return;
    }
    auto* waiter = new FormatThenSave(lsp, [this, target = QPointer<CodeEditor>(editor)] {
        if (target && target->document()->isModified()) {
            saveEditor(target);
        }
    });
    if (!startFormattingForSave(editor, lsp)) {
        delete waiter;
        saveEditor(editor);
    }
}

void MainWindow::saveAllWithActions() {
    for (CodeEditor* editor : editors()) {
        if (!editor->isSaving() && editor->document()->isModified()) {
            saveWithActions(editor);
        }
    }
}

bool MainWindow::startFormattingForSave(CodeEditor* editor, EditorLsp* lsp) {
    const QString language = editor->languageId();
    const QString choice = openSettings()->value(QLatin1StringView(PluginsSettingsPage::kFormatterPrefix) + language).toString();
    // 外掛排版程式不回報結束，存檔時不執行；自動選擇下有外掛排版程式時也一樣
    // Plugin formatters do not report their end, so they do not run on save, including when the automatic
    // choice would pick one.
    const auto& formatters = PluginRegistry::instance().formatters();
    const bool pluginApplies = std::any_of(formatters.cbegin(), formatters.cend(),
                                           [&language](const PluginFormatter& formatter) { return formatter.languages.contains(language); });
    if (choice.startsWith(QStringLiteral("plugin:")) || (choice.isEmpty() && pluginApplies) || !lsp->canFormat()) {
        return false;
    }
    if (language == QLatin1String("python") && pythonFormatterTools().contains(choice)) {
        lsp->formatWithTool(choice);
    } else {
        lsp->format();
    }
    return true;
}

void MainWindow::applyEditorConfig(CodeEditor* editor) {
    // 大檔案由讀取工作在解碼前套用同一份規則。
    // The large-file reader already resolves the rules before decoding.
    if (!editor->isLargeFile()) {
        new ConfigLoad(editor);
    }
}

}  // namespace je
