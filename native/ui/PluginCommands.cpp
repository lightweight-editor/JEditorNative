#include "ui/PluginCommands.h"

#include "core/BackgroundTasks.h"
#include "core/LanguageServers.h"
#include "core/LspTypes.h"
#include "core/PluginExecution.h"
#include "core/PluginFiles.h"
#include "core/PluginRegistry.h"
#include "ui/CodeEditor.h"
#include "ui/GitIntegration.h"
#include "ui/MainWindow.h"
#include "ui/PluginJobs.h"
#include "ui/ProjectView.h"
#include "ui/SettingsDialog.h"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSet>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <algorithm>
#include <type_traits>

namespace je {

namespace {

constexpr char kKeymapPrefix[] = "plugin.";

QMenu* topMenu(QMenuBar* bar, const QString& text) {
    for (QAction* action : bar->actions()) {
        if (action->menu() != nullptr && action->text() == text) {
            return action->menu();
        }
    }
    return nullptr;
}

void collectShortcuts(const QList<QAction*>& actions, QSet<QKeySequence>& taken) {
    for (QAction* action : actions) {
        if (QMenu* menu = action->menu()) {
            collectShortcuts(menu->actions(), taken);
            continue;
        }
        for (const QKeySequence& shortcut : action->shortcuts()) {
            taken.insert(shortcut);
        }
    }
}

template <class Work, class Finish>
void runTask(QObject* owner, QThreadPool* pool, const QString& title, Work work, Finish finish) {
    using Result = std::invoke_result_t<Work, const std::atomic_bool&>;
    auto* watcher = new QFutureWatcher<Result>(owner);
    auto token = std::make_shared<std::atomic_bool>(false);
    QObject::connect(watcher, &QObject::destroyed, [token] { token->store(true); });
    BackgroundTasks::instance().watch(watcher, title, [token] { token->store(true); });
    QObject::connect(watcher, &QFutureWatcherBase::finished, owner, [watcher, token, finish = std::move(finish)] {
        watcher->deleteLater();
        if (!token->load()) {
            finish(watcher->future().takeResult());
        }
    });
    watcher->setFuture(QtConcurrent::run(pool, [token, work = std::move(work)] { return work(*token); }));
}

struct Target {
    QPointer<CodeEditor> editor;
    QString path;
    int revision;
    int start;
    int end;

    bool unchanged() const {
        return editor && editor->filePath() == path && editor->textRevision() == revision
               && !editor->isReadOnly() && !editor->isLoading() && !editor->isSaving();
    }

    void replace(const QString& output, bool whole) const {
        if (whole) {
            editor->replaceDocumentText(output);
            return;
        }
        QTextCursor cursor(editor->document());
        cursor.beginEditBlock();
        cursor.setPosition(start);
        cursor.setPosition(end, QTextCursor::KeepAnchor);
        cursor.insertText(output);
        cursor.endEditBlock();
    }
};

bool readsSelection(const PluginCommand& command) {
    const auto variable = QStringLiteral("${selection}");
    return command.output == CommandOutput::ReplaceSelection || command.workingDirectory.contains(variable)
           || std::any_of(command.command.cbegin(), command.command.cend(),
                          [&variable](const QString& argument) { return argument.contains(variable); })
           || std::any_of(command.environment.cbegin(), command.environment.cend(),
                          [&variable](const auto& entry) { return entry.second.contains(variable); });
}

}  // namespace

PluginEvents& PluginEvents::instance() {
    static PluginEvents events;
    return events;
}

PluginCommandManager::PluginCommandManager(QMainWindow* window, Hooks hooks)
    : QObject(window), window_(window), hooks_(std::move(hooks)), resources_(std::make_shared<PluginResources>()) {}

PluginCommandManager::~PluginCommandManager() {
    if (markersToken_) {
        markersToken_->store(true);
    }
}

void PluginCommandManager::rebuild() {
    qDeleteAll(actions_);
    actions_.clear();
    commands_.clear();
    while (!createdMenus_.isEmpty()) {
        delete createdMenus_.takeLast();
    }
    QSet<QKeySequence> taken;
    collectShortcuts(window_->menuBar()->actions(), taken);
    for (const PluginInfo& plugin : PluginRegistry::instance().plugins()) {
        if (!plugin.enabled) {
            continue;
        }
        for (const PluginCommand& command : plugin.commands) {
            QAction* action = createAction(command, plugin);
            hostMenu(command.menu, plugin)->addAction(action);
            const QKeySequence shortcut = QKeySequence::fromString(command.shortcut, QKeySequence::PortableText);
            if (shortcut.isEmpty()) {
                continue;
            }
            if (taken.contains(shortcut)) {
                hooks_.log(tr("Plugin %1: %2 is already taken, so '%3' has no shortcut").arg(plugin.id, command.shortcut, command.title));
                continue;
            }
            action->setShortcut(shortcut);
            taken.insert(shortcut);
        }
    }
    refreshProjectMarkers();
}

QAction* PluginCommandManager::createAction(const PluginCommand& command, const PluginInfo& plugin) {
    auto* action = new QAction(pluginCommandTitle(plugin.id, command.title), window_);
    action->setProperty(kKeymapNameProperty, QLatin1StringView(kKeymapPrefix) + command.pluginId + u'.' + command.id);
    action->setToolTip(command.command.join(u' '));
    connect(action, &QAction::triggered, this, [this, action] {
        if (commands_.contains(action)) {
            run(commands_.value(action), QString());
        }
    });
    actions_.append(action);
    commands_.insert(action, command);
    return action;
}

QMenu* PluginCommandManager::subMenu(QMenu* parent, const QString& title) {
    for (QAction* action : parent->actions()) {
        if (action->menu() != nullptr && action->menu()->title() == title && createdMenus_.contains(action->menu())) {
            return action->menu();
        }
    }
    QMenu* menu = parent->addMenu(title);
    createdMenus_.append(menu);
    return menu;
}

QMenu* PluginCommandManager::hostMenu(const QString& placement, const PluginInfo& plugin) {
    QMenuBar* bar = window_->menuBar();
    const QString section = placement.section(u'/', 0, 0);
    const QString sub = placement.contains(u'/') ? placement.section(u'/', 1) : QString();
    QMenu* top = nullptr;
    if (section == QStringLiteral("Run")) {
        top = topMenu(bar, MainWindow::tr("R&un"));
    } else if (section == QStringLiteral("Code")) {
        top = topMenu(bar, MainWindow::tr("&Code"));
    } else if (section == QStringLiteral("VCS")) {
        top = topMenu(bar, GitIntegration::tr("&Git"));
    }
    QString submenu = sub;
    if (top == nullptr) {
        // Tools/<子選單>；ProjectView、Editor 位置的指令也列在 Tools/<外掛名稱>，才找得到也能設快捷鍵
        // Tools/<Sub>; ProjectView and Editor commands are listed under Tools/<plugin name> too, so they
        // can be found and bound.
        top = topMenu(bar, MainWindow::tr("&Tools"));
        if (top == nullptr) {
            top = bar->addMenu(MainWindow::tr("&Tools"));
            createdMenus_.append(top);
        }
        if (section != QStringLiteral("Tools") || sub.isEmpty()) {
            submenu = plugin.name;
        }
    }
    QMenu* host = submenu.isEmpty() ? top : subMenu(top, submenu);
    for (QMenu* menu : {top, host}) {
        connect(menu, &QMenu::aboutToShow, this, &PluginCommandManager::updateVisibility, Qt::UniqueConnection);
        // 選單關上後全部重新顯示：看不見的動作連快捷鍵都失效，執行時另外再檢查條件
        // Everything shows again once the menu closes: an invisible action loses its shortcut too, and
        // the conditions are checked again when a command runs.
        connect(menu, &QMenu::aboutToHide, this, &PluginCommandManager::showAllActions, Qt::UniqueConnection);
    }
    return host;
}

void PluginCommandManager::showAllActions() {
    for (QAction* action : std::as_const(actions_)) {
        action->setVisible(true);
    }
}

void PluginCommandManager::refreshProjectMarkers() {
    if (markersToken_) {
        markersToken_->store(true);
    }
    const auto root = hooks_.projectRoot ? hooks_.projectRoot() : QString();
    if (root.isEmpty()) {
        markers_.clear();
        return;
    }
    QSet<QString> markers;
    for (const auto& command : std::as_const(commands_)) {
        for (const auto& marker : command.when.projectFiles) {
            markers.insert(marker);
        }
    }
    if (markers.isEmpty()) {
        markers_.clear();
        return;
    }
    auto token = std::make_shared<std::atomic_bool>(false);
    markersToken_ = token;
    auto* watcher = new QFutureWatcher<QSet<QString>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
        watcher->deleteLater();
        if (!token->load()) {
            markers_ = watcher->future().takeResult();
        }
    });
    watcher->setFuture(QtConcurrent::run([root, markers, token] {
        QSet<QString> found;
        for (const auto& marker : markers) {
            if (token->load()) {
                break;
            }
            const auto path = QDir(root).filePath(marker);
            if (validPluginPath(marker) && QFileInfo(path).isFile()) {
                found.insert(path);
            }
        }
        return found;
    }));
}

bool PluginCommandManager::appliesHere(const CommandWhen& when, const CommandContext& context) const {
    return commandApplies(when, context, [this](const QString& path) { return markers_.contains(path); });
}

void PluginCommandManager::updateVisibility() {
    const auto context = contextFor(hooks_.currentEditor ? hooks_.currentEditor() : nullptr);
    for (QAction* action : std::as_const(actions_)) {
        action->setVisible(appliesHere(commands_.constFind(action)->when, context));
    }
}

CommandContext PluginCommandManager::contextFor(CodeEditor* editor, const QString& pathOverride) const {
    CommandContext context;
    context.projectRoot = hooks_.projectRoot ? hooks_.projectRoot() : QString();
    context.file = !pathOverride.isEmpty() ? pathOverride : (editor != nullptr ? editor->filePath() : QString());
    const bool sameFile = editor != nullptr && pathKey(editor->filePath()) == pathKey(context.file);
    context.language = sameFile ? editor->languageId() : languageIdForPath(context.file);
    if (sameFile) {
        const QTextCursor cursor = editor->textCursor();
        context.line = cursor.blockNumber() + 1;
        context.column = cursor.positionInBlock() + 1;
    }
    return context;
}

void PluginCommandManager::run(const PluginCommand& command, const QString& pathOverride) {
    QPointer<CodeEditor> editor = hooks_.currentEditor ? hooks_.currentEditor() : nullptr;
    auto context = contextFor(editor, pathOverride);
    if (!commandApplies(command.when, context, [](const QString&) { return true; })) {
        hooks_.status(tr("%1 does not apply here").arg(command.title));
        return;
    }
    if (!command.confirm.isEmpty() && QMessageBox::question(window_, command.title, command.confirm) != QMessageBox::Yes) {
        return;
    }
    if (askInputs(command, context) && context.projectRoot == hooks_.projectRoot()) {
        dispatch(editor, {command}, std::move(context));
    }
}

bool PluginCommandManager::askInputs(const PluginCommand& command, CommandContext& context) {
    constexpr int kMaxPrompts = 16;
    // 工作目錄也會代入變數，裡面的 ${input:…} 一樣要先問，否則會被換成空字串。
    // The working directory is substituted too, so its ${input:…} must be asked as well, or it
    // would expand to an empty string.
    const auto prompts = commandInputPrompts(command.command + QStringList{command.workingDirectory}, command.environment);
    if (prompts.size() > kMaxPrompts) {
        hooks_.status(tr("The input or output of %1 is too large").arg(command.title));
        return false;
    }
    for (const auto& prompt : prompts) {
        bool accepted = false;
        const QString value = QInputDialog::getText(window_, command.title, prompt, QLineEdit::Normal, QString(), &accepted);
        if (!accepted) {
            return false;
        }
        context.inputs.insert(prompt, value);
    }
    return true;
}

void PluginCommandManager::dispatch(CodeEditor* editor, const QList<PluginCommand>& commands, CommandContext context,
                                    std::function<void()> whenUnavailable) {
    const auto& command = commands.first();
    const auto output = command.output;
    const bool edit = output == CommandOutput::ReplaceSelection || output == CommandOutput::ReplaceDocument;
    const auto cursor = editor ? editor->textCursor() : QTextCursor();
    const Target target{editor, editor ? editor->filePath() : QString(), editor ? editor->textRevision() : 0,
                        cursor.selectionStart(), cursor.selectionEnd()};
    const auto title = command.title;
    if (edit && (!target.unchanged() || pathKey(target.path) != pathKey(context.file))) {
        hooks_.status(tr("%1 needs a writable editor").arg(title));
        return;
    }
    if (output == CommandOutput::ReplaceDocument && editor->currentText().size() > kMaxPluginEditUnits) {
        hooks_.status(tr("The input or output of %1 is too large").arg(title));
        return;
    }
    if (output == CommandOutput::ReplaceSelection && target.start == target.end) {
        hooks_.status(tr("%1 needs %2").arg(title, tr("a selection")));
        return;
    }
    if (editor && context.line && std::any_of(commands.cbegin(), commands.cend(), readsSelection)) {
        if (target.end - target.start > kMaxPluginEditUnits) {
            hooks_.status(tr("The input or output of %1 is too large").arg(title));
            return;
        }
        context.selection = editor->currentText().mid(target.start, target.end - target.start);
    }
    PluginRequest request;
    for (const auto& option : commands) {
        if (const auto* plugin = PluginRegistry::instance().plugin(option.pluginId)) {
            request.candidates.append({option, plugin->directory, plugin->settings});
        }
    }
    request.context = std::move(context);
    request.context.python = hooks_.python ? hooks_.python() : QString();
    request.discoveredPython = hooks_.discoveredPython ? hooks_.discoveredPython() : QString();
    request.input = edit ? (output == CommandOutput::ReplaceDocument ? editor->currentText() : request.context.selection) : QString();
    const auto root = request.context.projectRoot;
    const auto work = [request = std::move(request), resources = resources_](const std::atomic_bool& token) {
        return executePlugin(request, *resources, token);
    };
    runTask(this, pluginCommandPool(), title, work, [=, this](const PluginResult& result) {
        if (root != hooks_.projectRoot()) {
            return;
        }
        if (result.outcome == PluginResult::Outcome::Inapplicable) {
            if (whenUnavailable && target.unchanged()) {
                whenUnavailable();
            } else {
                hooks_.status(tr("%1 does not apply here").arg(title));
            }
            return;
        }
        if (!report(result)) {
            return;
        }
        if (edit && !target.unchanged()) {
            hooks_.status(tr("The document changed while the command ran; nothing was replaced"));
            return;
        }
        if (edit) {
            target.replace(result.detail, output == CommandOutput::ReplaceDocument);
        } else if (output == CommandOutput::Log) {
            hooks_.log(result.detail);
        }
        hooks_.status(tr("%1 finished").arg(result.title));
    });
}

bool PluginCommandManager::report(const PluginResult& result) {
    using Outcome = PluginResult::Outcome;
    const auto& title = result.title;
    const auto& launch = result.launch;
    switch (result.outcome) {
    case Outcome::Success:
        return true;
    case Outcome::Run:
        hooks_.runInPanel(title, launch);
        break;
    case Outcome::Terminal:
        hooks_.runInTerminal(QStringList{launch.program} + launch.arguments, launch.workingDirectory, launch.environment, title);
        break;
    case Outcome::EmptyCommand:
        hooks_.status(tr("%1 has no program to run").arg(title));
        break;
    case Outcome::MissingProgram:
        hooks_.status(tr("%1: %2 was not found in the project's environment or on PATH").arg(title, result.detail));
        break;
    case Outcome::UnsafeCommand:
        hooks_.log(QStringLiteral("%1: %2").arg(title, result.detail));
        hooks_.status(tr("%1 could not start safely; see the Log").arg(title));
        break;
    case Outcome::StartFailure:
        hooks_.status(tr("%1 could not start: %2").arg(title, result.detail));
        break;
    case Outcome::Failed:
        hooks_.log(result.detail);
        hooks_.status(tr("%1 failed with exit code %2; see the Log").arg(title).arg(result.exitCode));
        break;
    case Outcome::TooLarge:
        hooks_.status(tr("The input or output of %1 is too large").arg(title));
        break;
    case Outcome::Cancelled:
    case Outcome::Inapplicable:
        break;
    }
    return false;
}

QList<PluginFormatter> PluginCommandManager::formattersFor(const QString& languageId) const {
    QList<PluginFormatter> result;
    for (const PluginFormatter& formatter : PluginRegistry::instance().formatters()) {
        if (formatter.languages.contains(languageId)) {
            result.append(formatter);
        }
    }
    return result;
}

bool PluginCommandManager::formatWithPlugin(CodeEditor* editor, const QString& pluginId,
                                            std::function<void()> whenUnavailable) {
    if (!editor) {
        return false;
    }
    QList<PluginCommand> choices;
    const auto context = contextFor(editor);
    for (const auto& formatter : formattersFor(editor->languageId())) {
        if ((!pluginId.isEmpty() && formatter.pluginId != pluginId)
            || !commandApplies(formatter.when, context, [](const QString&) { return true; })) {
            continue;
        }
        PluginCommand command;
        command.pluginId = formatter.pluginId;
        command.id = QStringLiteral("format");
        command.title = tr("Reformat with %1").arg(formatter.pluginId);
        command.command = formatter.command;
        command.workingDirectory = QStringLiteral("${projectRoot}");
        command.output = CommandOutput::ReplaceDocument;
        command.when = formatter.when;
        choices.append(command);
    }
    if (choices.isEmpty()) {
        return false;
    }
    dispatch(editor, choices, context, std::move(whenUnavailable));
    return true;
}

void PluginCommandManager::attachEditor(CodeEditor* editor) {
    editor->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(editor, &QWidget::customContextMenuRequested, this, [this, editor](const QPoint& position) {
        std::unique_ptr<QMenu> menu(editor->createStandardContextMenu());
        // 主視窗標了 editorContextMenu 的動作（例如與剪貼簿比較）也放進右鍵選單
        // Main-window actions marked editorContextMenu (Compare with Clipboard, for example) join the context menu.
        for (QAction* extra : editor->window()->findChildren<QAction*>()) {
            if (extra->property("editorContextMenu").toBool()) {
                menu->addAction(extra);
            }
        }
        const auto context = contextFor(editor);
        bool separated = false;
        for (QAction* action : std::as_const(actions_)) {
            const PluginCommand command = commands_.value(action);
            if (command.menu.section(u'/', 0, 0) != QStringLiteral("Editor")
                || !appliesHere(command.when, context)) {
                continue;
            }
            if (!separated) {
                menu->addSeparator();
                separated = true;
            }
            menu->addAction(action);
        }
        menu->exec(editor->viewport()->mapToGlobal(position));
    });
}

void PluginCommandManager::extendProjectMenu(QMenu* menu, const QString& path) {
    const QList<PluginFileTemplate> templates = PluginRegistry::instance().fileTemplates();
    for (QAction* action : menu->actions()) {
        if (action->menu() != nullptr && action->text() == ProjectView::tr("New") && !templates.isEmpty()) {
            action->menu()->addSeparator();
            for (const PluginFileTemplate& entry : templates) {
                action->menu()->addAction(entry.name + QStringLiteral("…"), this,
                                          [this, entry, path] { createFromTemplate(entry, path); });
            }
        }
    }
    const auto context = contextFor(hooks_.currentEditor ? hooks_.currentEditor() : nullptr, path);
    bool separated = false;
    for (QAction* action : std::as_const(actions_)) {
        const PluginCommand command = commands_.value(action);
        if (command.menu.section(u'/', 0, 0) != QStringLiteral("ProjectView")
            || !appliesHere(command.when, context)) {
            continue;
        }
        if (!separated) {
            menu->addSeparator();
            separated = true;
        }
        menu->addAction(action->text(), this, [this, command, path] { run(command, path); });
    }
}

void PluginCommandManager::createFromTemplate(const PluginFileTemplate& entry, const QString& selectedPath) {
    const QString title = tr("New %1").arg(entry.name);
    QString name = QInputDialog::getText(window_, title, tr("Name:")).trimmed();
    if (name.isEmpty()) {
        return;
    }
    const auto root = hooks_.projectRoot();
    const auto work = [request = PluginTemplateRequest{entry, root, selectedPath, name}](const std::atomic_bool& token) {
        return createPluginFile(request, token);
    };
    runTask(this, pluginFilePool(), title, work, [this, root, title, name](const PluginTemplateResult& result) {
        using State = ProjectFileResult::Outcome;
        if (root != hooks_.projectRoot() || result.file.outcome == State::Cancelled) {
            return;
        }
        if (result.file.outcome == State::Applied) {
            hooks_.openFileAt(result.file.destination, result.caret);
            return;
        }
        if (result.file.outcome == State::AlreadyExists || result.file.outcome == State::Changed) {
            QMessageBox::warning(window_, title, tr("%1 already exists.").arg(name));
            return;
        }
        const auto detail = result.file.detail.isEmpty() ? tr("Check the template name and project path.") : result.file.detail;
        QMessageBox::warning(window_, title, tr("Could not create %1: %2").arg(name, detail));
    });
}

}  // namespace je
