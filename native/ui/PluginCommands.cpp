#include "ui/PluginCommands.h"

#include "core/Interpreter.h"
#include "core/JsonTranslator.h"
#include "core/LanguageServers.h"
#include "core/PluginRegistry.h"
#include "core/ProjectLifecycle.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/GitIntegration.h"
#include "ui/MainWindow.h"
#include "ui/ProjectView.h"
#include "ui/SettingsDialog.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QLocale>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>
#include <QTextBlock>

namespace je {

namespace {

constexpr char kKeymapPrefix[] = "plugin.";
constexpr QChar kParagraphSeparator = QChar(0x2029);

bool isFile(const QString& path) {
    return QFileInfo(path).isFile();
}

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

QStringList pathExtensions() {
#ifdef Q_OS_WIN
    const QString value = qEnvironmentVariable("PATHEXT", QStringLiteral(".COM;.EXE;.BAT;.CMD"));
    return value.split(u';', Qt::SkipEmptyParts);
#else
    return {};
#endif
}

// 程式輸出：統一成 \n，取代選取時去掉選取原本沒有的結尾換行
// Program output with \n line breaks; when replacing a selection, a final break the selection did not have is dropped.
QString normalizedOutput(const QByteArray& bytes, const QString& input) {
    QString text = QString::fromUtf8(bytes);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (!input.endsWith(u'\n') && text.endsWith(u'\n')) {
        text.chop(1);
    }
    return text;
}

}  // namespace

PluginEvents& PluginEvents::instance() {
    static PluginEvents events;
    return events;
}

PluginCommandManager::PluginCommandManager(QMainWindow* window, Hooks hooks)
    : QObject(window), window_(window), hooks_(std::move(hooks)) {}

PluginCommandManager::~PluginCommandManager() = default;

void PluginCommandManager::rebuild() {
    qDeleteAll(actions_);
    actions_.clear();
    commands_.clear();
    for (QMenu* menu : std::as_const(createdMenus_)) {
        delete menu;
    }
    createdMenus_.clear();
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
}

QAction* PluginCommandManager::createAction(const PluginCommand& command, const PluginInfo& plugin) {
    auto* action = new QAction(translatedTitle(plugin, command.title), window_);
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

void PluginCommandManager::updateVisibility() {
    for (QAction* action : std::as_const(actions_)) {
        const PluginCommand command = commands_.value(action);
        action->setVisible(commandApplies(command.when, contextFor(command, QString()), isFile));
    }
}

CommandContext PluginCommandManager::contextFor(const PluginCommand& command, const QString& pathOverride) const {
    CommandContext context;
    CodeEditor* editor = hooks_.currentEditor ? hooks_.currentEditor() : nullptr;
    context.projectRoot = hooks_.projectRoot();
    context.file = !pathOverride.isEmpty() ? pathOverride : (editor != nullptr ? editor->filePath() : QString());
    const bool sameFile = editor != nullptr && pathKey(editor->filePath()) == pathKey(context.file);
    context.language = sameFile ? editor->languageId() : languageIdForPath(context.file);
    if (sameFile) {
        const QTextCursor cursor = editor->textCursor();
        context.selection = cursor.selectedText().replace(kParagraphSeparator, u'\n');
        context.line = cursor.blockNumber() + 1;
        context.column = cursor.positionInBlock() + 1;
    }
    if (const PluginInfo* plugin = PluginRegistry::instance().plugin(command.pluginId)) {
        for (const PluginSetting& setting : plugin->settings) {
            context.settings.insert(setting.key, PluginRegistry::settingValue(*plugin, setting.key));
        }
    }
    return context;
}

void PluginCommandManager::run(const PluginCommand& command, const QString& pathOverride) {
    CommandContext context = contextFor(command, pathOverride);
    if (!commandApplies(command.when, context, isFile)) {
        hooks_.status(tr("%1 does not apply here").arg(command.title));
        return;
    }
    if (!command.confirm.isEmpty()
        && QMessageBox::question(window_, command.title, command.confirm) != QMessageBox::Yes) {
        return;
    }
    if (!askInputs(command, context)) {
        return;
    }
    context.python = hooks_.python();
    if (const PluginInfo* plugin = PluginRegistry::instance().plugin(command.pluginId)) {
        context.pluginDir = pluginDirectory(*plugin);
    }
    const std::optional<RunCommand> prepared = prepare(command, context);
    if (!prepared) {
        return;
    }
    const QString title = command.title;
    if (command.output == CommandOutput::Run
        || (command.output == CommandOutput::Terminal && !prepared->nativeArguments.isEmpty())) {
        // 批次檔要經 cmd.exe 的原生命令列，終端機分頁做不到：改在 Run 視窗執行
        // A batch file needs cmd.exe's native command line, which a terminal tab cannot take: it runs in the Run window.
        hooks_.runInPanel(title, *prepared);
    } else if (command.output == CommandOutput::Terminal) {
        hooks_.runInTerminal(QStringList{prepared->program} + prepared->arguments, prepared->workingDirectory,
                             prepared->environment, title);
    } else {
        runProcess(command, *prepared, context);
    }
}

bool PluginCommandManager::askInputs(const PluginCommand& command, CommandContext& context) {
    // 每個不同的提示只問一次 / Each distinct prompt is asked once.
    for (const QString& prompt : commandInputPrompts(command.command, command.environment)) {
        bool accepted = false;
        const QString value = QInputDialog::getText(window_, command.title, prompt, QLineEdit::Normal, QString(), &accepted);
        if (!accepted) {
            return false;
        }
        context.inputs.insert(prompt, value);
    }
    return true;
}

std::optional<RunCommand> PluginCommandManager::prepare(const PluginCommand& command, const CommandContext& context) {
    QStringList arguments = substituteCommandArguments(command.command, context);
    if (arguments.isEmpty()) {
        hooks_.status(tr("%1 has no program to run").arg(command.title));
        return std::nullopt;
    }
    const QString program = arguments.takeFirst();
    QProcessEnvironment environment = activatedEnvironment(QProcessEnvironment::systemEnvironment(), context.projectRoot, isFile);
    for (const auto& [name, value] : command.environment) {
        environment.insert(name, substituteCommandText(value, context));
    }
    const QStringList pathDirs = environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    const QString resolved =
        resolveCommandProgram(program, virtualEnvBinDirs(context.projectRoot), pathDirs, pathExtensions(), isFile);
    if (resolved.isEmpty()) {
        hooks_.status(tr("%1: %2 was not found in the project's environment or on PATH").arg(command.title, program));
        return std::nullopt;
    }
    const LaunchPlan plan = planLaunch(resolved, arguments, isFile);
    if (!plan.error.isEmpty()) {
        hooks_.log(QStringLiteral("%1: %2").arg(command.title, plan.error));
        hooks_.status(tr("%1 could not start safely; see the Log").arg(command.title));
        return std::nullopt;
    }
    QString directory = substituteCommandText(command.workingDirectory, context);
    if (directory.isEmpty() || !QFileInfo(directory).isDir()) {
        directory = context.projectRoot.isEmpty() ? QFileInfo(context.file).absolutePath() : context.projectRoot;
    }
    return RunCommand{plan.program, plan.arguments, directory, environment, plan.nativeArguments};
}

void PluginCommandManager::runProcess(const PluginCommand& command, const RunCommand& prepared, const CommandContext& context) {
    const bool replace = command.output == CommandOutput::ReplaceSelection || command.output == CommandOutput::ReplaceDocument;
    QPointer<CodeEditor> editor = hooks_.currentEditor ? hooks_.currentEditor() : nullptr;
    if (replace && (editor == nullptr || (command.output == CommandOutput::ReplaceSelection && context.selection.isEmpty()))) {
        hooks_.status(tr("%1 needs %2").arg(command.title, command.output == CommandOutput::ReplaceSelection ? tr("a selection") : tr("an editor")));
        return;
    }
    const QTextCursor cursor = editor != nullptr ? editor->textCursor() : QTextCursor();
    const bool whole = command.output == CommandOutput::ReplaceDocument;
    const int start = whole ? -1 : cursor.selectionStart();
    const int end = whole ? -1 : cursor.selectionEnd();
    const int revision = editor != nullptr ? editor->document()->revision() : 0;
    const QString input = !replace ? QString() : (whole ? editor->currentText() : context.selection);
    auto* process = new QProcess(this);
    process->setWorkingDirectory(prepared.workingDirectory);
    process->setProcessEnvironment(prepared.environment);
    process->setProgram(prepared.program);
    process->setArguments(prepared.arguments);
    if (!prepared.nativeArguments.isEmpty()) {
        process->setNativeArguments(prepared.nativeArguments);
    }
    const QString title = command.title;
    const CommandOutput output = command.output;
    connect(process, &QProcess::finished, this, [=, this](int exitCode, QProcess::ExitStatus status) {
        const QByteArray out = process->readAllStandardOutput();
        const QString errors = QString::fromUtf8(process->readAllStandardError()).trimmed();
        process->deleteLater();
        const bool ok = status == QProcess::NormalExit && exitCode == 0;
        if (output == CommandOutput::Log || !ok) {
            hooks_.log(QStringLiteral("%1 (exit %2)\n%3%4").arg(title).arg(exitCode).arg(QString::fromUtf8(out), errors));
        }
        if (ok && replace) {
            finishReplace(editor, start, end, revision, normalizedOutput(out, input));
        }
        hooks_.status(ok ? tr("%1 finished").arg(title) : tr("%1 failed with exit code %2; see the Log").arg(title).arg(exitCode));
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, title](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            hooks_.status(tr("%1 could not start: %2").arg(title, process->errorString()));
            process->deleteLater();
        }
    });
    process->start();
    process->write(input.toUtf8());
    process->closeWriteChannel();
}

void PluginCommandManager::finishReplace(QPointer<CodeEditor> editor, int start, int end, int revision, const QString& output) {
    if (editor == nullptr) {
        return;
    }
    // 程式跑的時候使用者又改了文件：不覆蓋，免得蓋掉新的修改
    // The user edited while the program ran: nothing is replaced, so the new edits survive.
    if (editor->document()->revision() != revision) {
        hooks_.status(tr("The document changed while the command ran; nothing was replaced"));
        return;
    }
    if (start < 0) {
        editor->replaceAllText(output);
        return;
    }
    QTextCursor cursor(editor->document());
    cursor.beginEditBlock();
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.insertText(output);
    cursor.endEditBlock();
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

bool PluginCommandManager::formatWithPlugin(CodeEditor* editor, const QString& pluginId) {
    if (editor == nullptr) {
        return false;
    }
    for (const PluginFormatter& formatter : formattersFor(editor->languageId())) {
        if (!pluginId.isEmpty() && formatter.pluginId != pluginId) {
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
        CommandContext context = contextFor(command, QString());
        if (!commandApplies(formatter.when, context, isFile)) {
            continue;
        }
        context.python = hooks_.python();
        // 準備失敗時（找不到程式等）已經在狀態列說明，也算處理過了
        // When preparing fails (program not found and so on) the status bar already says so; it counts as handled.
        if (const std::optional<RunCommand> prepared = prepare(command, context)) {
            runProcess(command, *prepared, context);
        }
        return true;
    }
    return false;
}

QString PluginCommandManager::pluginDirectory(const PluginInfo& plugin) {
    if (!plugin.builtIn) {
        return plugin.directory;
    }
    // 內建外掛在資源裡，外部程式讀不到：第一次用到時複製到暫存資料夾
    // A built-in plugin lives in the resources, which outside programs cannot read: copy it to a
    // temporary folder the first time it is needed.
    if (const auto it = extracted_.constFind(plugin.id); it != extracted_.constEnd()) {
        return it.value()->path();
    }
    auto folder = std::make_shared<QTemporaryDir>();
    QDirIterator it(plugin.directory, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        const QString target = folder->filePath(QDir(plugin.directory).relativeFilePath(file));
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile::copy(file, target);
    }
    extracted_.insert(plugin.id, folder);
    return folder->path();
}

QString PluginCommandManager::translatedTitle(const PluginInfo& plugin, const QString& title) const {
    const QString locale =
        resolveInterfaceLocale(openSettings()->value(QLatin1StringView(kInterfaceLanguageKey)).toString(), QLocale::system().name());
    for (const PluginContribution& table : plugin.translations) {
        if (table.locale != locale) {
            continue;
        }
        JsonTranslator translator;
        translator.loadFile(table.file);
        const QString translated = translator.translate(nullptr, title.toUtf8().constData());
        if (!translated.isEmpty()) {
            return translated;
        }
    }
    return title;
}

void PluginCommandManager::attachEditor(CodeEditor* editor) {
    editor->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(editor, &QWidget::customContextMenuRequested, this, [this, editor](const QPoint& position) {
        std::unique_ptr<QMenu> menu(editor->createStandardContextMenu());
        bool separated = false;
        for (QAction* action : std::as_const(actions_)) {
            const PluginCommand command = commands_.value(action);
            if (command.menu.section(u'/', 0, 0) != QStringLiteral("Editor")
                || !commandApplies(command.when, contextFor(command, QString()), isFile)) {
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
    const QString directory = QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath();
    const QList<PluginFileTemplate> templates = PluginRegistry::instance().fileTemplates();
    for (QAction* action : menu->actions()) {
        if (action->menu() != nullptr && action->text() == ProjectView::tr("New") && !templates.isEmpty()) {
            action->menu()->addSeparator();
            for (const PluginFileTemplate& entry : templates) {
                action->menu()->addAction(entry.name + QStringLiteral("…"), this,
                                          [this, entry, directory] { createFromTemplate(entry, directory); });
            }
        }
    }
    bool separated = false;
    for (QAction* action : std::as_const(actions_)) {
        const PluginCommand command = commands_.value(action);
        if (command.menu.section(u'/', 0, 0) != QStringLiteral("ProjectView")
            || !commandApplies(command.when, contextFor(command, path), isFile)) {
            continue;
        }
        if (!separated) {
            menu->addSeparator();
            separated = true;
        }
        menu->addAction(action->text(), this, [this, command, path] { run(command, path); });
    }
}

void PluginCommandManager::createFromTemplate(const PluginFileTemplate& entry, const QString& directory) {
    const QString title = tr("New %1").arg(entry.name);
    QString name = QInputDialog::getText(window_, title, tr("Name:")).trimmed();
    if (name.isEmpty()) {
        return;
    }
    if (!name.endsWith(u'.' + entry.extension, Qt::CaseInsensitive)) {
        name += u'.' + entry.extension;
    }
    const QString path = QDir(directory).filePath(name);
    if (QFileInfo::exists(path)) {
        QMessageBox::warning(window_, title, tr("%1 already exists.").arg(name));
        return;
    }
    const QString root = hooks_.projectRoot();
    QString text = expandFileTemplate(entry.body, {QFileInfo(name).completeBaseName(), QFileInfo(root).fileName(),
                                                  qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER")),
                                                  QDateTime::currentDateTime()});
    const qsizetype caret = text.indexOf(QStringLiteral("$0"));
    if (caret >= 0) {
        text.remove(caret, 2);
    }
    QDir().mkpath(directory);
    QSaveFile file(path);
    const QByteArray bytes = text.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        QMessageBox::warning(window_, title, tr("Could not create %1: %2").arg(name, file.errorString()));
        return;
    }
    hooks_.openFileAt(path, static_cast<int>(std::max<qsizetype>(0, caret)));
}

}  // namespace je
