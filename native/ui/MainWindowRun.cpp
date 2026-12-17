// MainWindow 的執行設定：工具列選單、執行與除錯、編輯對話框、Plots 面板。
// The run configurations of MainWindow: the toolbar selector, run and debug, the editing dialog and
// the Plots panel.

#include "ui/MainWindow.h"
#include "ui/UiMetrics.h"

#include "core/Interpreter.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/PlotsPanel.h"
#include "ui/PythonDiscovery.h"
#include "ui/QuickOpenDialog.h"
#include "ui/RunConfigDialog.h"
#include "ui/EditingTools.h"
#include "ui/RunPanel.h"
#include "ui/AppearancePage.h"
#include "ui/EditorViewPage.h"
#include "ui/InterpreterPage.h"
#include "ui/PluginSettingsPages.h"
#include "ui/ProjectSettingsPages.h"
#include "ui/SettingsDialog.h"
#include "ui/TerminalPanel.h"

#include <QMenuBar>

#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QStatusBar>
#include <QToolBar>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kSelectorWidth = 150;
constexpr char kRunConfigsKey[] = "runConfigs";
constexpr char kSelectedRunKey[] = "selectedRun";
constexpr char kImportedKey[] = "runConfigsImported";
// 選單最後一項「編輯設定」的資料值，不可能是設定名稱 / The data of the last "Edit" item; never a configuration name.
const QString kEditItem = QStringLiteral("<edit configurations>");

constexpr int kIconSize = 16;
// 以 4 倍解析度畫，放大的介面與高 DPI 螢幕上仍然清楚 / Drawn at 4x, sharp on scaled UIs and high-DPI screens.
constexpr int kIconResolution = 4;
constexpr int kIconMargin = 3;
const QColor kRunColour(0x5f, 0xb8, 0x65);
const QColor kStopColour(0xdb, 0x5c, 0x5c);

enum class ToolIcon { Run, Debug, Stop, Sidebar, Panel, Search };

// 自己畫的小圖示：不用表情符號字型（會載入很大的備援字型），任何主題下都清楚
// Small hand-drawn icons: no emoji glyphs (they pull in a large fallback font), clear on any theme.
QIcon toolIcon(ToolIcon kind) {
    QPixmap pixmap(kIconSize * kIconResolution, kIconSize * kIconResolution);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.scale(kIconResolution, kIconResolution);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    const QRectF box(kIconMargin, kIconMargin, kIconSize - 2 * kIconMargin, kIconSize - 2 * kIconMargin);
    if (kind == ToolIcon::Sidebar || kind == ToolIcon::Panel) {
        painter.setPen(QPen(QColor(0x53, 0xa6, 0xbb), 1.4));
        painter.drawRoundedRect(box.adjusted(-1, 0, 1, 0), 1.5, 1.5);
        if (kind == ToolIcon::Sidebar) {
            painter.drawLine(QPointF(6, 3), QPointF(6, 13));
        } else {
            painter.drawLine(QPointF(2, 9), QPointF(14, 9));
        }
    } else if (kind == ToolIcon::Search) {
        painter.setPen(QPen(QColor(0x53, 0xa6, 0xbb), 1.6, Qt::SolidLine, Qt::RoundCap));
        painter.drawEllipse(QPointF(6.5, 6.5), 4, 4);
        painter.drawLine(QPointF(9.5, 9.5), QPointF(13.5, 13.5));
    } else if (kind == ToolIcon::Run) {
        painter.setBrush(kRunColour);
        painter.drawPolygon(QPolygonF({box.topLeft(), QPointF(box.right(), box.center().y()), box.bottomLeft()}));
    } else if (kind == ToolIcon::Stop) {
        painter.setBrush(kStopColour);
        painter.drawRoundedRect(box, 1, 1);
    } else {
        // 蟲：身體加三對腳 / A bug: a body with three pairs of legs.
        painter.setPen(QPen(kRunColour, 1.2));
        for (const double y : {box.top() + 3, box.center().y(), box.bottom() - 2}) {
            painter.drawLine(QPointF(box.left() - 1, y), QPointF(box.right() + 1, y));
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(kRunColour);
        painter.drawEllipse(box.adjusted(2, 1, -2, 0));
    }
    return QIcon(pixmap);
}

}  // namespace

void MainWindow::createRunToolbar(QAction* file, QAction* command) {
    // 像 PyCharm 右上角的執行設定選單與執行、除錯、停止鈕
    // Like PyCharm's run configuration selector with Run, Debug and Stop at the top right.
    auto* toolbar = new QToolBar(tr("Run"), this);
    toolbar->setObjectName("RunToolbar");
    toolbar->setMovable(false);
    projectDock_->toggleViewAction()->setIcon(toolIcon(ToolIcon::Sidebar));
    bottomDock_->toggleViewAction()->setIcon(toolIcon(ToolIcon::Panel));
    toolbar->addAction(projectDock_->toggleViewAction());
    toolbar->addAction(bottomDock_->toggleViewAction());
    toolbar->addSeparator();
    file->setIcon(toolIcon(ToolIcon::Search));
    toolbar->addAction(file);
    toolbar->addAction(command);
    auto* spacer = new QWidget(toolbar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);
    runSelector_ = new QComboBox(toolbar);
    runSelector_->setMinimumContentsLength(scaled(kSelectorWidth) / fontMetrics().averageCharWidth());
    runSelector_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    toolbar->addWidget(runSelector_);
    toolbar->addAction(toolIcon(ToolIcon::Run), tr("Run"), this, [this] { runSelected(); })->setToolTip(tr("Run (Shift+F10)"));
    toolbar->addAction(toolIcon(ToolIcon::Debug), tr("Debug"), this, [this] { debugSelected(); })
        ->setToolTip(tr("Debug (Shift+F9)"));
    addCoverageToolbarAction(toolbar, nullptr);
    toolbar->addAction(toolIcon(ToolIcon::Stop), tr("Stop"), this, [this] {
        run_->stop();
        debugSession_->stop();
    })->setToolTip(tr("Stop (Ctrl+F2)"));
    addToolBar(Qt::TopToolBarArea, toolbar);
    connect(runSelector_, &QComboBox::activated, this, [this](int index) {
        const QString value = runSelector_->itemData(index).toString();
        if (value == kEditItem) {
            refreshRunSelector();
            editRunConfigs();
            return;
        }
        selectedRun_ = value;
        saveRunConfigs();
    });

    plots_ = new PlotsPanel(this);
    plotsDock_ = new QDockWidget(tr("Plots"), this);
    plotsDock_->setObjectName("PlotsDock");
    plotsDock_->setWidget(plots_);
    addDockWidget(Qt::RightDockWidgetArea, plotsDock_);
    plotsDock_->hide();
    connect(plots_, &PlotsPanel::plotAdded, plotsDock_, &QDockWidget::show);
}

void MainWindow::refreshRunSelector() {
    const QSignalBlocker blocker(runSelector_);
    runSelector_->clear();
    runSelector_->addItem(tr("Current File"), QString());
    for (const RunConfig& config : std::as_const(runConfigs_)) {
        runSelector_->addItem(config.name, config.name);
    }
    runSelector_->insertSeparator(runSelector_->count());
    runSelector_->addItem(tr("Edit Configurations…"), kEditItem);
    const int index = runSelector_->findData(selectedRun_);
    runSelector_->setCurrentIndex(index >= 0 ? index : 0);
}

void MainWindow::loadRunConfigs() {
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString group = projectGroup(projectRoot_) + u'/';
    runConfigs_ = runConfigsFromJson(
        QJsonDocument::fromJson(settings->value(group + QLatin1StringView(kRunConfigsKey)).toByteArray()).array());
    selectedRun_ = settings->value(group + QLatin1StringView(kSelectedRunKey)).toString();
    // 第一次開這個專案時，接手使用者在 PyCharm 裡建好的執行設定
    // The first time a project opens here, take over the run configurations the user made in PyCharm.
    if (!settings->value(group + QLatin1StringView(kImportedKey)).toBool()) {
        settings->setValue(group + QLatin1StringView(kImportedKey), true);
        const QList<RunConfig> imported = importPyCharmRunConfigs(projectRoot_);
        if (!imported.isEmpty() && runConfigs_.isEmpty()) {
            runConfigs_ = imported;
            selectedRun_ = imported.first().name;
            saveRunConfigs();
            appendLog(tr("Imported %n run configuration(s) from PyCharm", nullptr, static_cast<int>(imported.size())));
        }
    }
    refreshRunSelector();
}

void MainWindow::saveRunConfigs() {
    if (projectRoot_.isEmpty()) {
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString group = projectGroup(projectRoot_) + u'/';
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
        statusBar()->showMessage(tr("Open a Python file or choose a run configuration"), kStatusMessageMs);
    }
}

std::optional<RunCommand> MainWindow::commandFor(const RunConfig& config) {
    if (!saveAll()) {
        return std::nullopt;
    }
    const QString interpreter = projectInterpreter();
    if (interpreter.isEmpty() && config.interpreter.isEmpty()) {
        offerPythonSetup(tr("Run"));
        return std::nullopt;
    }
    const QString root = projectRoot_.isEmpty() ? QFileInfo(config.target).absolutePath() : projectRoot_;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    if (openSettings()->value(QLatin1StringView(kShowPlotsKey), true).toBool()) {
        environment = plots_->prepareEnvironment(environment);
    }
    return buildRunCommand(config, root, interpreter, environment);
}

void MainWindow::runConfig(const RunConfig& config) {
    if (const std::optional<RunCommand> command = commandFor(config)) {
        // pytest 的設定交給測試執行器，結果會列成樹 / pytest configurations go to the test runner, which lists results as a tree.
        if (isTestKind(config.kind)) {
            runPytest(config.name, *command);
            return;
        }
        showBottomPanel(run_);
        run_->run(config.name, *command);
    }
}

void MainWindow::debugConfig(const RunConfig& config) {
    const std::optional<RunCommand> command = commandFor(config);
    if (!command) {
        return;
    }
    DebugLaunch launch;
    launch.python = command->program;
    launch.workingDirectory = command->workingDirectory;
    launch.environment = command->environment;
    launch.arguments = QProcess::splitCommand(config.parameters);
    if (config.kind == RunConfig::Kind::Module) {
        launch.module = config.target;
    } else if (isTestKind(config.kind)) {
        // 測試用和執行時相同的參數除錯：pytest 走 -m pytest，unittest／doctest 走內嵌的執行器
        // Tests are debugged with the arguments they run with: pytest through -m pytest, unittest and
        // doctest through the embedded runner.
        const QStringList arguments = command->arguments;
        const qsizetype module = arguments.indexOf(QStringLiteral("-m"));
        if (module >= 0 && module + 1 < arguments.size()) {
            launch.module = arguments[module + 1];
            launch.arguments = arguments.mid(module + 2);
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
    startDebugging(launch);
}

void MainWindow::editRunConfigs() {
    RunConfigDialog dialog(runConfigs_, projectRoot_, selectedRun_, this);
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
    dialog.addPage(new GeneralSettingsPage);
    dialog.addPage(new AppearancePage);
    dialog.addPage(new EditorViewPage(decorations_));
    dialog.addPage(new EditorSettingsPage);
    dialog.addPage(new InterpreterPage(projectRoot_, projectInterpreter()));
    dialog.addPage(new PythonToolsPage);
    dialog.addPage(new LanguagesSettingsPage);
    dialog.addPage(new RunSettingsPage);
    dialog.addPage(new KeymapSettingsPage(actions));
    dialog.addPage(new VersionControlPage);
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
    editing_->applySettings();
    const bool indentOnPaste = settings->value(QLatin1StringView(kIndentOnPasteKey), true).toBool();
    for (CodeEditor* editor : editors()) {
        editor->setIndentOnPaste(indentOnPaste);
    }
    terminal_->setDefaultShell(QProcess::splitCommand(settings->value(settings_keys::kTerminalShell).toString()));
    enforceTabLimit();
}

QString MainWindow::projectInterpreter() const {
    // 專案自己的直譯器優先，再來是全域設定，最後自動找（.venv、PATH）
    // The project's own interpreter first, then the global setting, then automatic lookup (.venv, PATH).
    const std::unique_ptr<QSettings> settings = openSettings();
    QString configured = settings->value(projectKey(projectRoot_, QLatin1StringView(settings_keys::kProjectInterpreter))).toString();
    if (configured.isEmpty()) {
        configured = settings->value(settings_keys::kInterpreter).toString();
    }
    if (!configured.isEmpty()) {
        return configured;
    }
    const QString found = findPythonInterpreter(projectRoot_);
    if (!found.isEmpty()) {
        return found;
    }
    // 不在 PATH 上的安裝（uv、python.org 的使用者安裝）由已快取的搜尋結果補上
    // Installs not on PATH (uv, python.org per-user) come from the cached discovery results.
    const QStringList discovered = PythonDiscovery::instance().interpreters();
    return discovered.isEmpty() ? QString() : discovered.first();
}

}  // namespace je
