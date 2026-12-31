// MainWindow 的執行設定：工具列選單、執行與除錯、編輯對話框、Plots 面板。
// The run configurations of MainWindow: the toolbar selector, run and debug, the editing dialog and
// the Plots panel.

#include "ui/MainWindow.h"
#include "ui/UiMetrics.h"

#include "core/BeforeLaunch.h"
#include "core/FileIndex.h"
#include "core/FrameworkRun.h"
#include "core/Interpreter.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/GitExtras.h"
#include "ui/GitIntegration.h"
#include "ui/GitLogPanel.h"
#include "ui/LspManager.h"
#include "ui/MainMenuBar.h"
#include "ui/MainToolbarWidgets.h"
#include "ui/NavigationActions.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/PlotsPanel.h"
#include "ui/PythonDiscovery.h"
#include "ui/PythonPackagesPanel.h"
#include "ui/QuickOpenDialog.h"
#include "ui/RunConfigDialog.h"
#include "ui/RunJobs.h"
#include "ui/EditingTools.h"
#include "ui/RunPanel.h"
#include "ui/AppearancePage.h"
#include "ui/DatabasePanel.h"
#include "ui/DebugPanel.h"
#include "ui/DevContainerSession.h"
#include "ui/DatabaseSettingsPage.h"
#include "ui/EditorViewPage.h"
#include "ui/InterpreterPage.h"
#include "ui/NotificationsPanel.h"
#include "ui/RemoteHostsPanel.h"
#include "ui/RemoteInterpretersPage.h"
#include "ui/PluginSettingsPages.h"
#include "ui/ProjectSettingsPages.h"
#include "ui/ProjectStructurePage.h"
#include "ui/SettingsDialog.h"
#include "ui/TerminalPanel.h"
#include "ui/ToolDock.h"
#include "ui/TrayIcon.h"

#include <QMenuBar>
#include <QToolButton>

#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMessageBox>
#include <QStatusBar>
#include <QToolBar>
#include <QTabWidget>

#include <algorithm>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kSelectorWidth = 240;
constexpr int kHeaderIconSize = 18;
constexpr int kRunToolbarHeight = 38;
constexpr char kRunConfigsKey[] = "runConfigs";
constexpr char kSelectedRunKey[] = "selectedRun";
constexpr char kImportedKey[] = "runConfigsImported";
// 選單最後一項「編輯設定」的資料值，不可能是設定名稱 / The data of the last "Edit" item; never a configuration name.
const QString kEditItem = QStringLiteral("<edit configurations>");
// 建議的框架設定：資料值是這個前綴加上 detectedRunConfigs_ 的索引 / A suggested framework configuration: this
// prefix followed by its index in detectedRunConfigs_.
const QString kSuggestedItem = QStringLiteral("<suggested configuration>");

struct BeforeLaunchHooks {
    BeforeLaunchChain::Prepare prepare;
    /// 前置工作都成功後啟動主程式 / Starts the launch itself once every task succeeded.
    std::function<void()> launch;
    std::function<void(const QString&)> fail;
    /// 未設定時不把 Run 視窗帶到前面（Activate tool window 關閉）/ Unset when "Activate tool window" is off.
    std::function<void()> showRun;
};

// 外部指令的輸出放在主設定的分頁 / External commands write to the launched configuration's tab.
bool writesRunTab(const BeforeLaunchPlan& plan) {
    return std::any_of(plan.steps.cbegin(), plan.steps.cend(),
                       [](const LaunchStep& step) { return step.kind == LaunchStep::Kind::Command; });
}

// 前置工作的每一步都在 Run 視窗跑：另一個設定用它自己的分頁，外部指令接在主設定的分頁裡。
// 這串工作掛在 Run 面板下，面板的 Stop 才能在兩步之間取消它。
// Every before-launch step runs in the Run window: another configuration in its own tab, external
// commands one after another in the launched configuration's tab. The chain is a child of the Run
// panel, whose Stop cancels it between steps.
void launchAfterTasks(RunPanel* run, FileIndex* index, const RunConfig& config, const QList<RunConfig>& configs,
                      const QString& root, BeforeLaunchHooks hooks) {
    BeforeLaunchPlan plan = planBeforeLaunch(config, configs);
    if (!plan.error.isEmpty()) {
        hooks.fail(plan.error);
        return;
    }
    if (plan.steps.isEmpty()) {
        hooks.launch();
        return;
    }
    auto* chain = new BeforeLaunchChain(std::move(plan.steps), root, run);
    chain->setPrepare(std::move(hooks.prepare));
    const auto wrote = std::make_shared<bool>(false);
    chain->setLaunch([run, title = config.name, wrote, show = hooks.showRun](const LaunchStep& step, const RunCommand& command) {
        if (show) {
            show();
        }
        if (step.kind == LaunchStep::Kind::Configuration) {
            return run->run(step.config.name, command);
        }
        RunOptions options;
        options.keepOutput = std::exchange(*wrote, true);
        options.displayCommand = MainWindow::tr("Before launch: %1 %2")
                                     .arg(QDir::toNativeSeparators(command.program), command.arguments.join(u' '));
        return run->run(title, command, std::move(options));
    });
    QObject::connect(chain, &BeforeLaunchChain::finished, run,
                     [chain, launch = std::move(hooks.launch), fail = std::move(hooks.fail)](bool succeeded, const QString& message) {
        chain->deleteLater();
        if (succeeded) {
            launch();
        } else {
            fail(message);
        }
    });
    // 換專案時不再跑舊專案的工作 / A project switch cancels the old project's tasks.
    if (index) {
        QObject::connect(index, &FileIndex::projectChanged, chain, &BeforeLaunchChain::cancel);
    }
    chain->start();
}

}  // namespace

void MainWindow::createRunToolbar() {
    // 像 PyCharm New UI 的標題列：左邊是主選單、專案與分支，右邊是執行設定、執行鈕、搜尋與設定
    // Like PyCharm's New UI header: the main menu, project and branch on the left; the run configuration, the run
    // buttons, search and settings on the right.
    auto* toolbar = new QToolBar(tr("Run"), this);
    toolbar->setObjectName("RunToolbar");
    toolbar->setMovable(false);
    toolbar->setContextMenuPolicy(Qt::PreventContextMenu);
    toolbar->setMinimumHeight(scaled(kRunToolbarHeight));
    toolbar->setIconSize(QSize(scaled(kHeaderIconSize), scaled(kHeaderIconSize)));
    auto* menu = qobject_cast<MainMenuBar*>(menuBar());
    if (menu != nullptr) {
        QAction* open = toolbar->addAction(icon(IconId::Menu), tr("Main Menu"), menu, &MainMenuBar::openFirstMenu);
        open->setToolTip(tr("Main Menu") + QStringLiteral("  Alt+\\"));
        open->setVisible(menu->isFolded());
        connect(menu, &MainMenuBar::foldingChanged, open, &QAction::setVisible);
    }
    const auto clone = [this] { git_->extras()->cloneRepository(); };
    auto* project = new ProjectWidget({[this] { return projectRoot_; }, [this] { newProject(); }, [this] { openFolderDialog(); },
                                       clone, [this](const QString& root) { requestOpenProject(root); }, [this] { closeProject(); }},
                                      toolbar);
    auto* vcs = new VcsWidget(git_, {clone, [this] { showSettings(VersionControlPage::tr("Version Control")); }},
                              icon(IconId::Branch, IconTone::Muted), toolbar);
    // 開關專案都會改 Project 視窗的標題；同名的專案靠 projectChanged / Opening and closing a project retitle the
    // Project window; projectChanged covers two projects with the same name.
    connect(projectDock_, &QDockWidget::windowTitleChanged, project, &ProjectWidget::refresh);
    connect(projectDock_, &QDockWidget::windowTitleChanged, vcs, &VcsWidget::refresh);
    connect(fileIndex_, &FileIndex::projectChanged, project, &ProjectWidget::refresh);
    toolbar->addWidget(project);
    toolbar->addWidget(vcs);
    auto* spacer = new QWidget(toolbar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);
    addRunControls(toolbar);
    if (menu != nullptr) {
        menu->setHeader(toolbar, runSelector_);
    }
    addHeaderButtons(toolbar);
    addToolBar(Qt::TopToolBarArea, toolbar);
}

void MainWindow::addHeaderButtons(QToolBar* toolbar) {
    toolbar->addSeparator();
    QAction* search = toolbar->addAction(icon(IconId::Search), tr("Search Everywhere"), this, [this] { navigation_->searchEverywhere(); });
    search->setToolTip(tr("Search Everywhere") + QStringLiteral("  ") + tr("Double Shift"));
    settingsAction_->setIcon(icon(IconId::Settings));
    toolbar->addAction(settingsAction_);
}

void MainWindow::createPlots() {
    plots_ = new PlotsPanel(this);
    auto* dock = new ToolDock(tr("Plots"), this);
    dock->setObjectName("PlotsDock");
    dock->setWidget(plots_);
    addDockWidget(Qt::RightDockWidgetArea, dock);
    dock->hide();
    connect(plots_, &PlotsPanel::plotAdded, dock, [dock] {
        dock->show();
        dock->raise();
    });
    connect(plots_, &PlotsPanel::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
}

void MainWindow::addRunControls(QToolBar* toolbar) {
    runSelector_ = new QComboBox(toolbar);
    runSelector_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    runSelector_->setMaximumWidth(scaled(kSelectorWidth));
    runSelector_->setFrame(false);
    runSelector_->setToolTip(tr("Run Configuration"));
    runSelector_->setAccessibleName(runSelector_->toolTip());
    toolbar->addWidget(runSelector_);
    toolbar->addAction(icon(IconId::Run, IconTone::Success), tr("Run"), this, [this] { runSelected(); })->setToolTip(tr("Run (Shift+F10)"));
    toolbar->addAction(icon(IconId::Debug, IconTone::Success), tr("Debug"), this, [this] { debugSelected(); })
        ->setToolTip(tr("Debug (Shift+F9)"));
    addCoverageToolbarAction(toolbar, nullptr);
    toolbar->addAction(icon(IconId::Stop, IconTone::Error), tr("Stop"), this, [this] {
        run_->stop();
        debugSession_->stop();
    })->setToolTip(tr("Stop (Ctrl+F2)"));
    connect(runSelector_, &QComboBox::activated, this, [this](int index) {
        const QString value = runSelector_->itemData(index).toString();
        if (value == kEditItem) {
            refreshRunSelector();
            editRunConfigs();
            return;
        }
        if (value.startsWith(kSuggestedItem)) {
            addSuggestedRunConfig(value.mid(kSuggestedItem.size()).toInt());
            return;
        }
        selectedRun_ = value;
        saveRunConfigs();
    });
}

void MainWindow::refreshRunSelector() {
    if (auto* services = findChild<ServicesPanel*>()) {
        services->setConfigs(runConfigs_);
    }
    const QSignalBlocker blocker(runSelector_);
    runSelector_->clear();
    runSelector_->addItem(tr("Current File"), QString());
    for (const RunConfig& config : std::as_const(runConfigs_)) {
        runSelector_->addItem(config.name, config.name);
    }
    runSelector_->insertSeparator(runSelector_->count());
    // 還沒有任何設定時，像 PyCharm 先建議專案裡偵測到的框架 / With no configuration yet, suggest the detected
    // frameworks first, as PyCharm does.
    if (runConfigs_.isEmpty() && !projectRoot_.isEmpty()) {
        for (qsizetype i = 0; i < detectedRunConfigs_.size(); ++i) {
            runSelector_->addItem(tr("Add %1").arg(detectedRunConfigs_.at(i).name), kSuggestedItem + QString::number(i));
        }
    }
    runSelector_->addItem(runConfigs_.isEmpty() ? tr("Add Configuration…") : tr("Edit Configurations…"), kEditItem);
    if (manageTaskAction_ != nullptr) {
        manageTaskAction_->setEnabled(djangoRunConfig().has_value());
    }
    const int index = runSelector_->findData(selectedRun_);
    runSelector_->setCurrentIndex(index >= 0 ? index : 0);
}

void MainWindow::loadRunConfigs() {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString group = projectGroup(projectRoot_) + u'/';
    runConfigs_ = runConfigsFromJson(
        QJsonDocument::fromJson(settings->value(group + QLatin1StringView(kRunConfigsKey)).toByteArray()).array());
    selectedRun_ = settings->value(group + QLatin1StringView(kSelectedRunKey)).toString();
    // 上一個專案偵測到的框架不能留給這個專案 / The previous project's frameworks never carry over.
    detectedRunConfigs_.clear();
    detectRunFrameworks();
    refreshRunSelector();
    const auto imported = group + QLatin1StringView(kImportedKey);
    if (projectRoot_.isEmpty() || settings->value(imported).toBool() || !runConfigs_.isEmpty()) {
        return;
    }
    discoverRunConfigs(this, fileIndex_, projectRoot_, [this, imported, root = projectRoot_](RunImport result) {
        if (root != projectRoot_ || !runConfigs_.isEmpty() || openSettings()->value(imported).toBool()) {
            return;
        }
        if (result.limited) {
            appendLog(tr("Some configurations could not be read or exceeded the import limit."));
        }
        openSettings()->setValue(imported, true);
        if (!result.items.isEmpty()) {
            runConfigs_ = std::move(result.items);
            selectedRun_ = runConfigs_.first().name;
            saveRunConfigs();
            refreshRunSelector();
            appendLog(tr("Imported %n run configuration(s) from PyCharm", nullptr, static_cast<int>(runConfigs_.size())));
        }
    });
}

void MainWindow::saveRunConfigs() {
    if (projectRoot_.isEmpty()) {
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString group = projectGroup(projectRoot_) + u'/';
    settings->setValue(group + QLatin1StringView(kImportedKey), true);
    settings->setValue(group + QLatin1StringView(kRunConfigsKey),
                       QJsonDocument(runConfigsToJson(runConfigs_)).toJson(QJsonDocument::Compact));
    settings->setValue(group + QLatin1StringView(kSelectedRunKey), selectedRun_);
}

std::optional<RunConfig> MainWindow::selectedRunConfig() const {
    for (const RunConfig& config : runConfigs_) {
        if (config.name == selectedRun_) {
            return config;
        }
    }
    CodeEditor* editor = currentEditor();
    if (editor == nullptr || editor->languageId() != "python") {
        return std::nullopt;
    }
    return configForFile(editor->filePath());
}

void MainWindow::runSelected() {
    if (const std::optional<RunConfig> config = selectedRunConfig()) {
        runConfig(*config);
    } else {
        statusBar()->showMessage(tr("Open a Python file or choose a run configuration"), kStatusMessageMs);
    }
}

void MainWindow::debugSelected() {
    if (const std::optional<RunConfig> config = selectedRunConfig()) {
        debugConfig(*config);
    } else {
        debugCurrentFile();
    }
}

// 準備一個設定的指令；失敗時已在狀態列說明，以空指令回呼，前置工作才不會一直等。
// Prepare one configuration's command. A failure is reported on the status bar and answered with an empty command, so a
// before-launch chain never waits forever.
void MainWindow::prepareTarget(const RunConfig& target, const std::optional<RemoteHost>& host, bool mayAsk, std::function<void(RunCommand)> done) {
    RunPreparation request;
    request.config = target;
    request.layout = projectRoot_.isEmpty() ? ProjectLayout(QFileInfo(target.target).absolutePath()) : fileIndex_->layout();
    request.remote = host;
    if (!host) {
        request.discovered = PythonDiscovery::instance().interpreters();
        if (openSettings()->value(QLatin1StringView(kShowPlotsKey), true).toBool()) {
            request.setupPlots = plots_->setup();
        }
    }
    prepareRun(this, fileIndex_, std::move(request), [this, mayAsk, done = std::move(done)](PreparedRun result) {
        RunCommand failed;
        if (result.needsPython) {
            failed.error = tr("The project has no Python interpreter");
            if (mayAsk) {
                offerPythonSetup(tr("Run"));
            }
        } else if (!result.error.isEmpty()) {
            failed.error = result.error;
            statusBar()->showMessage(result.error, kStatusMessageMs);
        } else if (result.command.program.isEmpty()) {
            failed.error = tr("Choose a script file and a shell executable such as bash or pwsh.");
            statusBar()->showMessage(failed.error, kStatusMessageMs);
        } else {
            if (!result.command.remote) {
                plots_->watch(result.plotFolder);
            } else if (const int port = result.command.forwardedPort; port > 0 && result.command.remote->shared && !devContainer_->publishes(port)) {
                appendLog(tr("The Dev Container does not publish port %1, so a browser on this computer cannot reach it. Add it to "
                             "\"appPort\" in devcontainer.json (to \"ports\" in a Compose file) and rebuild.").arg(port));
                statusBar()->showMessage(tr("Port %1 is not published by the Dev Container. See the Log window.").arg(port), kStatusMessageMs);
            }
            done(std::move(result.command));
            return;
        }
        done(std::move(failed));
    });
}

void MainWindow::prepareCommand(const RunConfig& config, std::function<void(RunCommand)> ready, RunPlace place,
                                const std::function<void(const QString&)>& failed) {
    const auto host = place == RunPlace::Project ? remoteProjectHost() : std::nullopt;
    const BeforeLaunchChain::Prepare prepare = [this, host, mayAsk = !failed](const RunConfig& target, std::function<void(RunCommand)> done) {
        if (!host) {
            prepareTarget(target, {}, mayAsk, std::move(done));
            return;
        }
        uploadForRemoteRun(*host, [this, host, target, mayAsk, done = std::move(done)](bool uploaded) {
            if (uploaded) {
                prepareTarget(target, host, mayAsk, done);
            } else {
                RunCommand none;
                none.error = tr("The changed files could not be uploaded to the remote host");
                done(std::move(none));
            }
        });
    };
    const auto launch = [prepare, config, failed, ready = std::move(ready)] {
        prepare(config, [failed, ready](RunCommand command) {
            if (!command.program.isEmpty()) {
                ready(std::move(command));
            } else if (failed) {
                failed(command.error);
            }
        });
    };
    const auto fail = [this, failed](const QString& message) {
        statusBar()->showMessage(message, kStatusMessageMs);
        appendLog(message);
        if (failed) {
            failed(message);
        }
    };
    const std::function<void()> show = [this] { showToolPanel(run_); };
    launchAfterTasks(run_, fileIndex_, config, runConfigs_, projectRoot_,
                     {prepare, launch, fail, config.activateToolWindow ? show : nullptr});
}

void MainWindow::runConfig(const RunConfig& config) {
    if (!saveAll([this, config] { runConfig(config); })) {
        return;
    }
    prepareCommand(config, [this, config](const RunCommand& command) {
        // pytest 的設定交給測試執行器，結果會列成樹 / pytest configurations go to the test runner, which lists results as a tree.
        if (isTestKind(config.kind)) {
            runPytest(config.name, command);
            return;
        }
        if (config.activateToolWindow) {
            showToolPanel(run_);
        }
        RunOptions options;
        if (!config.beforeLaunch.isEmpty() || command.remote) {
            // 重新執行也要先跑前置工作，遠端專案則要先上傳改過的檔案；外部指令的輸出留在同一分頁的上方。
            // A rerun runs the before-launch tasks again, and a remote project uploads changed files first; external
            // command output stays above in this tab.
            options.rerun = [this, config] { runConfig(config); };
            options.keepOutput = writesRunTab(planBeforeLaunch(config, runConfigs_));
        }
        run_->run(config.name, command, std::move(options));
    });
}

void MainWindow::debugConfig(const RunConfig& config) {
    if (config.kind == RunConfig::Kind::Shell) {
        statusBar()->showMessage(tr("Shell scripts support Run only. Choose a Python configuration for debugging or coverage."),
                                 kStatusMessageMs);
        return;
    }
    if (!saveAll([this, config] { debugConfig(config); })) {
        return;
    }
    // 網頁伺服器除錯時不用重新載入器（見 configForDebugger）/ Web servers debug without their reloader (see
    // configForDebugger).
    prepareCommand(configForDebugger(config), [this, config](const RunCommand& command) { startDebugging(debugLaunch(config, command)); });
}

DebugLaunch MainWindow::debugLaunch(const RunConfig& config, const RunCommand& command) const {
    DebugLaunch launch;
    launch.python = command.program;
    launch.workingDirectory = command.workingDirectory;
    launch.environment = command.environment;
    launch.orderedCases = command.orderedCases;
    launch.targetCase = command.targetCase;
    launch.arguments = QProcess::splitCommand(config.parameters);
    if (config.kind == RunConfig::Kind::Module) {
        launch.module = config.target;
    } else if (config.kind != RunConfig::Kind::Script) {
        // 測試與工具沿用執行指令的模組及參數 / Debug tests and tools with the module and arguments used by Run.
        const QStringList arguments = command.arguments;
        // Django 從 manage.py 開始，參數裡的 -m 不是模組 / Django starts at manage.py; a -m among its arguments is no module.
        const bool django = config.kind == RunConfig::Kind::DjangoServer || config.kind == RunConfig::Kind::DjangoManage;
        const qsizetype module = django ? -1 : arguments.indexOf(QStringLiteral("-m"));
        if (module >= 0 && module + 1 < arguments.size()) {
            launch.module = arguments[module + 1];
            launch.arguments = arguments.mid(module + 2);
            if (!launch.orderedCases.isEmpty()) {
                launch.pythonArguments = arguments.first(module);
            }
        } else {
            const qsizetype runner = std::find_if(arguments.cbegin(), arguments.cend(),
                                                  [](const QString& a) { return a.endsWith(QStringLiteral(".py")); })
                                     - arguments.cbegin();
            launch.program = arguments.value(runner);
            launch.arguments = arguments.mid(runner + 1);
        }
    } else {
        launch.program = QFileInfo(config.target).isAbsolute() ? config.target : QDir(projectRoot_).filePath(config.target);
    }
    if (command.remote) {
        launch.remote = command.remote;
        launch.remoteCommand = command;
        launch.remoteCommand->arguments = (launch.module.isEmpty() ? QStringList{launch.program}
                                                                   : QStringList{QStringLiteral("-m"), launch.module})
                                          + launch.arguments;
    }
    return launch;
}

void MainWindow::editRunConfigs() {
    RunConfigDialog dialog(runConfigs_, projectRoot_, selectedRun_, this);
    dialog.setSuggestions(detectedRunConfigs_);
    // 專案可能剛加了 manage.py 之類：對話框開著時重新偵測，結果直接給「+」選單。
    // The project may have just gained a manage.py or the like: detect again while the dialog is open and hand the
    // result straight to its "+" menu.
    detectRunFrameworks([this, open = QPointer<RunConfigDialog>(&dialog)] {
        if (open) {
            open->setSuggestions(detectedRunConfigs_);
        }
    });
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    runConfigs_ = dialog.configs();
    if (!dialog.selectedName().isEmpty()) {
        selectedRun_ = dialog.selectedName();
    }
    saveRunConfigs();
    refreshRunSelector();
}

void MainWindow::runPopup() {
    auto* dialog = new QuickOpenDialog(this, tr("Run configuration"));
    QList<QuickItem> items;
    for (const RunConfig& config : std::as_const(runConfigs_)) {
        items.append({config.name, runKindName(config.kind) + QStringLiteral("  ") + config.target, config.name});
    }
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
        selectedRun_ = value.toString();
        saveRunConfigs();
        refreshRunSelector();
        runSelected();
    });
    dialog->popup();
}

void MainWindow::showSettings(const QString& page) {
    SettingsDialog dialog(this);
    QList<QAction*> actions;
    for (QAction* menuAction : menuBar()->actions()) {
        if (QMenu* menu = menuAction->menu()) {
            for (QAction* action : menu->actions()) {
                if (!action->isSeparator() && !action->text().isEmpty() && action->menu() == nullptr) {
                    actions.append(action);
                }
            }
        }
    }
    // 照 PyCharm 的分類排列，長清單分段才好找 / Grouped by PyCharm's categories so the long list is easy to scan.
    const QString behaviour = tr("Appearance & Behavior");
    dialog.addPage(new GeneralSettingsPage, behaviour);
    dialog.addPage(new AppearancePage, behaviour);
    dialog.addPage(new SystemSettingsPage, behaviour);
    dialog.addPage(new NotificationsSettingsPage, behaviour);
    dialog.addPage(new KeymapSettingsPage(actions));
    const QString editor = tr("Editor");
    dialog.addPage(new EditorViewPage(decorations_), editor);
    dialog.addPage(new EditorSettingsPage, editor);
    dialog.addPage(new VersionControlPage);
    const QString project = tr("Project");
    auto* structure = new ProjectStructurePage(fileIndex_->layout());
    connect(structure, &ProjectStructurePage::layoutApplied, this, &MainWindow::setProjectLayout);
    dialog.addPage(structure, project);
    dialog.addPage(new InterpreterPage(projectRoot_, projectInterpreter()), project);
    dialog.addPage(new RemoteInterpretersPage(projectRoot_), project);
    const QString languages = tr("Languages & Frameworks");
    dialog.addPage(new LanguagesSettingsPage, languages);
    dialog.addPage(new DatabaseSettingsPage, languages);
    const QString tools = tr("Tools");
    dialog.addPage(new PythonToolsPage, tools);
    dialog.addPage(new RunSettingsPage, tools);
    dialog.addPage(new PluginsSettingsPage);
    if (!page.isEmpty()) {
        dialog.showPage(page);
    }
    connect(&dialog, &SettingsDialog::applied, this, &MainWindow::applySettings);
    dialog.exec();
}

void MainWindow::applySettings() {
    const std::unique_ptr<QSettings> settings = openSettings();
    applyKeymap();
    if (auto* panel = findChild<RemoteHostsPanel*>()) {
        panel->refreshProfiles(projectRoot_);
    }
    if (auto* panel = findChild<DatabasePanel*>()) {
        panel->refreshSources();
    }
    editing_->applySettings();
    const bool indentOnPaste = settings->value(QLatin1StringView(kIndentOnPasteKey), true).toBool();
    for (CodeEditor* editor : editors()) {
        editor->setIndentOnPaste(indentOnPaste);
    }
    terminal_->setDefaultShell(QProcess::splitCommand(settings->value(settings_keys::kTerminalShell).toString()));
    if (debugPanel_ != nullptr) {
        debugPanel_->reloadSettings();
    }
    enforceTabLimit();
    lsp_->refreshPythonInterpreter();
    if (auto* panel = findChild<PythonPackagesPanel*>()) panel->syncEnvironment(projectRoot_);
}

QString MainWindow::projectInterpreter() const {
    return resolveProjectPython(projectRoot_, PythonDiscovery::instance().interpreters());
}

}  // namespace je
