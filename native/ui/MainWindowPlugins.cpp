// MainWindow 的外掛部分：外掛指令、外掛排版程式、新檔範本與 EditorConfig。
// The plugin part of MainWindow: plugin commands, plugin formatters, file templates and EditorConfig.

#include "core/EditorConfig.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/LspManager.h"
#include "ui/MainWindow.h"
#include "ui/PluginCommands.h"
#include "ui/PluginSettingsPages.h"
#include "ui/ProjectView.h"
#include "ui/RunPanel.h"
#include "ui/TerminalPanel.h"

#include <QFile>
#include <QMessageBox>
#include <QStatusBar>
#include <QTextCursor>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;

}  // namespace

void MainWindow::createPluginCommands() {
    PluginCommandManager::Hooks hooks;
    hooks.currentEditor = [this] { return currentEditor(); };
    hooks.projectRoot = [this] { return projectRoot_; };
    hooks.python = [this] { return projectInterpreter(); };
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
    if (lsp != nullptr && choice == QStringLiteral("ruff")) {
        lsp->formatWithRuff();
        return;
    }
    if (choice.isEmpty() && pluginCommands_->formatWithPlugin(editor, QString())) {
        return;
    }
    if (lsp != nullptr) {
        lsp->format();
    }
}

void MainWindow::applyEditorConfig(CodeEditor* editor) {
    // 從檔案的資料夾往上讀 .editorconfig（每層只看一個小檔）/ Read .editorconfig upwards from the file's folder (one small file per level).
    const ConfigReader read = [](const QString& path) -> std::optional<QString> {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return std::nullopt;
        }
        return QString::fromUtf8(file.readAll());
    };
    const EditorConfigRules rules = editorConfigRules(resolveEditorConfig(editor->filePath(), read));
    if (!rules.isEmpty()) {
        editor->applyEditorConfig(rules);
    }
}

}  // namespace je
