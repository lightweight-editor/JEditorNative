#include "RestoreWorkingDirectory.h"

#include "core/GitRepository.h"
#include "core/Settings.h"
#include "ui/ActionRow.h"
#include "ui/CodeEditor.h"
#include "ui/EmptyHint.h"
#include "ui/FindBar.h"
#include "ui/GitIntegration.h"
#include "ui/MainMenuBar.h"
#include "ui/MainWindow.h"
#include "ui/TabPageRow.h"
#include "ui/ToolDock.h"
#include "ui/ToolWindows.h"
#include "ui/TrayIcon.h"

#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPixmap>
#include <QProcess>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QToolBar>
#include <QToolButton>

#include <memory>

namespace {

constexpr int kSettleMs = 300;
constexpr int kFewLayouts = 3;
constexpr int kRestMs = 15000;

/// 數一個元件收到幾次某種事件 / Counts how often a widget receives one kind of event.
class EventCounter final : public QObject {
public:
    EventCounter(QObject* watched, QEvent::Type type) : type_(type) { watched->installEventFilter(this); }
    int count = 0;

protected:
    bool eventFilter(QObject*, QEvent* event) override {
        count += event->type() == type_ ? 1 : 0;
        return false;
    }

private:
    QEvent::Type type_;
};

// 停駐窗可能到開啟專案時才建立，從應用程式觀察它是否曾以浮動視窗出現。
// The dock may be created as the project opens. Watch the application for even a brief floating window.
class FloatingAgentShows final : public QObject {
public:
    FloatingAgentShows() { qApp->installEventFilter(this); }
    bool seen = false;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Show && watched->objectName() == "AgentsDock") {
            if (const auto* dock = qobject_cast<QDockWidget*>(watched); dock && dock->isFloating()) {
                seen = true;
            }
        }
        return false;
    }
};

/// Qt 在 macOS 上停用 Alt 加字母的助記符 / Qt turns Alt mnemonics off on macOS.
bool hasMnemonics() {
    return !QKeySequence::mnemonic("&E").isEmpty();
}

bool triggerCommand(const QMainWindow& window, const QString& text) {
    for (QAction* action : window.findChildren<QAction*>()) {
        if (action->text().remove(u'&') == text) {
            action->trigger();
            return true;
        }
    }
    return false;
}

void closeMenu(je::MainMenuBar* menu) {
    while (QWidget* popup = QApplication::activePopupWidget()) {
        popup->close();
    }
    menu->clearFocus();
    // offscreen 平台關掉選單後不會自己還回作用中視窗 / The offscreen platform does not give the window its activation back.
    menu->window()->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(menu->window()));
    QTRY_COMPARE(menu->height(), 0);
}

}  // namespace

/// 圖示列、停駐窗、收合的主選單與編輯器上方的尋找列 / The stripes, the docks, the folding menu and the find bar
/// above the editor.
class TestToolWindows : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(branding);
        QVERIFY(!QPixmap(":/branding/feather.png").isNull());
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void cleanupTestCase() {
        // 最後一個視窗剛關閉時，取消中的 Git 查詢會由應用程式收尾。
        // After the last window closes, the application finishes reaping any cancelled Git queries.
        QTRY_VERIFY(qApp->findChildren<QProcess*>(Qt::FindDirectChildrenOnly).isEmpty());
    }

    void init() { je::openSettings()->clear(); }

    // 開啟專案會變更程序工作目錄；離開它，暫存專案才能刪除 / Opening a project changes the working directory; leaving it lets the
    // temporary project be removed.
    void cleanup() { QDir::setCurrent(QDir::rootPath()); }

    void aButtonOpensAndClosesItsToolWindow() {
        QMainWindow window;
        je::ToolWindows tools(&window);
        auto* log = new QLabel("log");
        auto* run = new QLabel("run");
        tools.addPanel("log", log, "Log");
        tools.addPanel("run", run, "Run");
        window.show();
        auto* button = window.findChild<QToolButton*>("tool.run");
        QVERIFY(button);
        button->click();
        QVERIFY(tools.isShowing(run));
        QVERIFY(!tools.isShowing(log));
        QTRY_VERIFY(button->isChecked());
        QCOMPARE(tools.currentPanel(), run);
        button->click();
        QVERIFY(!tools.isShowing(run));
        QTRY_VERIFY(!button->isChecked());
    }

    void onlyPinnedOrOpenToolWindowsHaveAButton() {
        QMainWindow window;
        je::ToolWindows tools(&window);
        auto* log = new QLabel("log");
        tools.addPanel("log", log, "Log");
        tools.addPanel("run", new QLabel("run"), "Run");
        window.show();
        QTRY_VERIFY(window.findChild<QToolButton*>("tool.run")->isVisible());
        QTRY_VERIFY(!window.findChild<QToolButton*>("tool.log")->isVisible());
        tools.reveal(log);
        QTRY_VERIFY(window.findChild<QToolButton*>("tool.log")->isVisible());
        tools.conceal(log);
        QTRY_VERIFY(!window.findChild<QToolButton*>("tool.log")->isVisible());
    }

    void theMenuActionOpensAToolWindowThatDoesNotExistYet() {
        QMainWindow window;
        je::ToolWindows tools(&window);
        QPointer<QLabel> panel;
        QAction open("Show &Notifications", &window);
        open.setShortcut(QKeySequence("Ctrl+9"));
        connect(&open, &QAction::triggered, &window, [&] {
            if (panel == nullptr) {
                panel = new QLabel("notifications");
                tools.addPanel("notifications", panel, "Notifications");
            }
            tools.reveal(panel);
        });
        tools.link("notifications", &open);
        window.show();
        auto* button = window.findChild<QToolButton*>("tool.notifications");
        QTRY_VERIFY(button->toolTip().startsWith("Show Notifications") && button->toolTip().contains("9"));
        button->click();
        QVERIFY(panel != nullptr && tools.isShowing(panel));
        // 通知預設在右側 / Notifications start on the right.
        QCOMPARE(window.dockWidgetArea(tools.homeOf(panel)), Qt::RightDockWidgetArea);
    }

    void bothSidesCanBeOpenAndAPageCanLeaveAndReturn() {
        QMainWindow window;
        je::ToolWindows tools(&window);
        auto* run = new QLabel("run");
        auto* chat = new QLabel("chat");
        tools.addPanel("run", run, "Run");
        tools.addPanel("assistant", chat, "AI Assistant");
        window.show();
        QVERIFY(tools.reveal(run) && tools.reveal(chat));
        QVERIFY(tools.isShowing(run) && tools.isShowing(chat));
        auto* dock = tools.homeOf(run);
        QVERIFY(dock && dock != tools.homeOf(chat));
        QTabWidget editor;
        tools.conceal(run);
        dock->setWidget(nullptr);
        editor.addTab(run, "Run");
        QVERIFY(tools.owns(run));
        QVERIFY(!tools.reveal(run));
        QVERIFY(dock->isHidden());
        QVERIFY(tools.isShowing(chat));
        editor.removeTab(0);
        tools.takeBack(run);
        QVERIFY(tools.reveal(run));
    }

    void panelsOnTheSameSideCanSplitFloatAndCloseIndependently() {
        QMainWindow window;
        window.setCentralWidget(new QWidget);
        window.resize(1100, 700);
        je::ToolWindows tools(&window);
        auto* run = new QLineEdit("keep me");
        auto* log = new QLabel("log");
        tools.addPanel("run", run, "Run");
        tools.addPanel("log", log, "Log");
        window.show();
        auto* first = tools.homeOf(run);
        auto* second = tools.homeOf(log);
        QVERIFY(first && second && first != second);
        QVERIFY(tools.reveal(run) && tools.reveal(log));
        QTRY_VERIFY(window.tabifiedDockWidgets(first).contains(second));
        QTRY_VERIFY(tools.isShowing(log) && !tools.isShowing(run));
        window.findChild<QToolButton*>("tool.run")->click();
        QTRY_VERIFY(tools.isShowing(run) && !tools.isShowing(log));
        QVERIFY(!second->isHidden());
        window.addDockWidget(Qt::BottomDockWidgetArea, second, Qt::Horizontal);
        QTRY_VERIFY(tools.isShowing(run) && tools.isShowing(log));
        QVERIFY(!first->geometry().intersects(second->geometry()));
        auto* detach = first->findChild<QToolButton*>("floatTool");
        QVERIFY(detach);
        detach->click();
        QTRY_VERIFY(first->isFloating());
        QVERIFY(second->close());
        QVERIFY(tools.isShowing(run));
        detach->click();
        QTRY_VERIFY(!first->isFloating());
        QCOMPARE(window.dockWidgetArea(first), Qt::BottomDockWidgetArea);
        QCOMPARE(run->text(), QString("keep me"));
        QVERIFY(second->isHidden());
    }

    void aLatePanelRestoresItsPositionAndResetsWithTheOthers() {
        QMainWindow source;
        je::ToolWindows tools(&source);
        auto* services = new QLabel("services");
        tools.addPanel("services", services, "Services");
        source.addDockWidget(Qt::TopDockWidgetArea, tools.homeOf(services));
        source.show();
        QVERIFY(tools.reveal(services));

        QMainWindow restored;
        je::ToolWindows other(&restored);
        other.captureDefaults();
        const auto initial = restored.saveState();
        QVERIFY(restored.restoreState(source.saveState()));
        restored.show();
        auto* copy = new QLabel("services");
        other.addPanel("services", copy, "Services");
        QVERIFY(other.reveal(copy));
        auto* dock = other.homeOf(copy);
        QCOMPARE(restored.dockWidgetArea(dock), Qt::TopDockWidgetArea);
        dock->setFloating(true);
        QVERIFY(restored.restoreState(initial));
        other.resetLateDocks();
        QVERIFY(!dock->isFloating() && dock->isHidden());
        QCOMPARE(restored.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
    }

    void aRestoredFloatingToolWaitsForItsWindow() {
        QMainWindow source;
        je::ToolWindows tools(&source);
        auto* agents = new QLabel("agents");
        tools.addPanel("agents", agents, "Agents");
        source.show();
        QVERIFY(tools.reveal(agents));
        tools.homeOf(agents)->setFloating(true);

        QMainWindow restored;
        je::ToolWindows other(&restored);
        QVERIFY(restored.restoreState(source.saveState()));
        auto* copy = new QLabel("agents");
        other.addPanel("agents", copy, "Agents");
        auto* dock = other.homeOf(copy);
        QVERIFY(dock && dock->isFloating());
        QVERIFY(!dock->isVisible());
        QVERIFY(other.reveal(copy));
        QVERIFY(!dock->isVisible());
        restored.show();
        QVERIFY(dock->isFloating() && dock->isVisible());
        restored.hide();
        QVERIFY(!dock->isVisible());
        restored.show();
        QVERIFY(dock->isVisible());
        QVERIFY(restored.close());
        QVERIFY(!dock->isVisible());
    }

    void hidingAWindowKeepsOnlyItsOpenFloatingTools() {
        QMainWindow window;
        je::ToolWindows tools(&window);
        auto* panel = new QLabel("agents");
        tools.addPanel("agents", panel, "Agents");
        window.show();
        QVERIFY(tools.reveal(panel));
        auto* dock = tools.homeOf(panel);
        dock->setFloating(true);
        window.hide();
        QVERIFY(!dock->isVisible());
        tools.conceal(panel);
        window.show();
        QVERIFY(!dock->isVisible());
        QVERIFY(tools.reveal(panel));
        QVERIFY(dock->isVisible());
        tools.conceal(panel);
        window.hide();
        window.show();
        QVERIFY(!dock->isVisible());
    }

    void closingAHiddenWindowRestoresOnlyTheToolsThatWereOpen() {
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            auto* project = window.findChild<QDockWidget*>("ProjectDock");
            auto* run = window.findChild<QDockWidget*>("RunDock");
            QVERIFY(project && run);
            project->setFloating(true);
            run->show();
            run->setFloating(true);
            QVERIFY(project->isVisible() && run->isVisible());
            window.hide();
            QVERIFY(!project->isVisible() && !run->isVisible());
            run->hide();
            QVERIFY(window.close());
        }
        {
            je::MainWindow window;
            window.startWith(project_.path());
            auto* project = window.findChild<QDockWidget*>("ProjectDock");
            auto* run = window.findChild<QDockWidget*>("RunDock");
            QVERIFY(project && run && !project->isVisible() && !run->isVisible());
            window.show();
            QVERIFY(project->isFloating() && project->isVisible());
            QVERIFY(run->isFloating() && !run->isVisible());
            project->hide();
            QVERIFY(window.close());
        }
        je::MainWindow reopened;
        reopened.startWith(project_.path());
        reopened.show();
        auto* project = reopened.findChild<QDockWidget*>("ProjectDock");
        QVERIFY(project && !project->isVisible());
    }

    void quittingFromTheTrayKeepsFloatingToolsUntilTheirWindowCloses() {
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            auto* tray = qApp->findChild<je::TrayIcon*>();
            QVERIFY(tray);
            auto* agents = window.findChild<QDockWidget*>("AgentsDock");
            auto* project = window.findChild<QDockWidget*>("ProjectDock");
            QVERIFY(agents && project);
            agents->setFloating(true);
            project->setFloating(true);
            QVERIFY(agents->isVisible() && project->isVisible());

            // 模擬使用者在儲存提示按「取消」 / Simulate cancelling the save prompt.
            struct CancelClose final : QObject {
                bool eventFilter(QObject*, QEvent* event) override {
                    if (event->type() != QEvent::Close) {
                        return false;
                    }
                    event->ignore();
                    return true;
                }
            } cancel;
            QDialog prompt(&window);
            prompt.setModal(true);
            prompt.installEventFilter(&cancel);
            prompt.show();
            QCOMPARE(QApplication::activeModalWidget(), &prompt);
            QVERIFY(QMetaObject::invokeMethod(tray, "quit"));
            QVERIFY(prompt.isVisible() && window.isVisible() && agents->isVisible() && project->isVisible());
            prompt.hide();

            window.installEventFilter(&cancel);
            QVERIFY(QMetaObject::invokeMethod(tray, "quit"));
            QVERIFY(window.isVisible() && agents->isVisible() && project->isVisible());
            window.removeEventFilter(&cancel);
            QVERIFY(QMetaObject::invokeMethod(tray, "quit"));
            QVERIFY(!window.isVisible() && !agents->isVisible() && !project->isVisible());
        }
        je::MainWindow reopened;
        reopened.startWith(project_.path());
        reopened.show();
        for (const auto* name : {"AgentsDock", "ProjectDock"}) {
            auto* dock = reopened.findChild<QDockWidget*>(name);
            QVERIFY(dock && dock->isFloating() && dock->isVisible());
        }
    }

    void aMinimizedLaunchKeepsTheFloatingAgentsPanelOpenForLater() {
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            auto* dock = window.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock);
            dock->setFloating(true);
            QVERIFY(window.close());
        }
        {
            je::MainWindow window;
            window.startWith(project_.path());
            auto* dock = window.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock && dock->isFloating() && !dock->isVisible());
            window.showMinimized();
            QCoreApplication::processEvents();
            QVERIFY(!dock->isVisible());
            window.showNormal();
            QTRY_VERIFY(dock->isVisible());
            window.hide();
            QVERIFY(window.close());
        }
        je::MainWindow reopened;
        reopened.startWith(project_.path());
        reopened.show();
        auto* dock = reopened.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isFloating() && dock->isVisible());
    }

    void aToolDockedWhileTheWindowIsHiddenReappearsWithIt() {
        QMainWindow window;
        je::ToolWindows tools(&window);
        auto* panel = new QLabel("agents");
        tools.addPanel("agents", panel, "Agents");
        window.show();
        QVERIFY(tools.reveal(panel));
        auto* dock = tools.homeOf(panel);
        dock->setFloating(true);
        window.hide();
        dock->setFloating(false);
        QVERIFY(!dock->isVisible());
        window.show();
        QVERIFY(!dock->isFloating() && dock->isVisible());
    }

    void agentsMovedIntoAnEditorTabDoNotReopenAsASeparateWindow_data() {
        QTest::addColumn<bool>("maximized");
        QTest::newRow("normal") << false;
        QTest::newRow("maximized") << true;
    }

    void agentsMovedIntoAnEditorTabDoNotReopenAsASeparateWindow() {
        QFETCH(bool, maximized);
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            if (maximized) {
                window.showMaximized();
                QCoreApplication::processEvents();
            }
            auto* dock = window.findChild<QDockWidget*>("AgentsDock");
            auto* tabs = window.findChild<QTabWidget*>("EditorTabs");
            QVERIFY(dock && tabs);
            auto* panel = dock->widget();
            dock->setFloating(true);
            QVERIFY(dock->isFloating());
            QVERIFY(triggerCommand(window, "Open as Editor Tab"));
            QCOMPARE(tabs->currentWidget(), panel);
            QCOMPARE(panel->window(), &window);
            QVERIFY(window.close());
        }
        je::MainWindow reopened;
        reopened.startWith(project_.path());
        reopened.show();
        QVERIFY(QTest::qWaitForWindowExposed(&reopened));
        auto* dock = reopened.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isVisible());
        QVERIFY(!dock->isFloating());
        QCOMPARE(reopened.dockWidgetArea(dock), Qt::RightDockWidgetArea);
    }

    void aMaximizedLayoutFromAnotherProjectKeepsAgentsOnTheChosenSide() {
        QTemporaryDir other;
        QVERIFY(other.isValid());
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            auto* dock = window.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock);
            QCOMPARE(window.dockWidgetArea(dock), Qt::RightDockWidgetArea);
            window.openProject(other.path());
            window.addDockWidget(Qt::LeftDockWidgetArea, dock);
            window.showMaximized();
            QCoreApplication::processEvents();
            QCOMPARE(window.dockWidgetArea(dock), Qt::LeftDockWidgetArea);
            QVERIFY(window.close());
        }
        je::MainWindow reopened;
        reopened.startWith(project_.path());
        reopened.show();
        QVERIFY(QTest::qWaitForWindowExposed(&reopened));
        auto* dock = reopened.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isVisible() && !dock->isFloating());
        QCOMPARE(reopened.dockWidgetArea(dock), Qt::RightDockWidgetArea);
    }

    void reopeningAnEnlargedWindowKeepsAgentsOnTheRight_data() {
        QTest::addColumn<bool>("fullScreen");
        QTest::newRow("maximized") << false;
        QTest::newRow("full screen") << true;
    }

    void reopeningAnEnlargedWindowKeepsAgentsOnTheRight() {
        QFETCH(bool, fullScreen);
        QSize enlarged;
        int dockWidth = 0;
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            // 寬面板在放大前的視窗裡放不下 / The wide panel cannot fit at the window's normal size.
            window.resize(window.minimumSizeHint());
            if (fullScreen) {
                window.showFullScreen();
            } else {
                window.showMaximized();
            }
            QCoreApplication::processEvents();
            auto* dock = window.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock && dock->isVisible() && !dock->isFloating());
            QCOMPARE(window.dockWidgetArea(dock), Qt::RightDockWidgetArea);
            enlarged = window.size();
            window.resizeDocks({dock}, {enlarged.width() / 2}, Qt::Horizontal);
            QCoreApplication::processEvents();
            dockWidth = dock->width();
            QVERIFY(window.close());
        }
        FloatingAgentShows floating;
        je::MainWindow reopened;
        reopened.startWith(QString());
        reopened.show();
        QVERIFY(QTest::qWaitForWindowExposed(&reopened));
        auto* dock = reopened.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isVisible() && !dock->isFloating() && !floating.seen);
        // 沒有停駐區的子元件也會回報未浮動。確認它確實排在編輯區右邊。
        // An unplaced child also reports that it isn't floating. Check its position beside the editor.
        QCOMPARE(reopened.dockWidgetArea(dock), Qt::RightDockWidgetArea);
        QVERIFY(dock->geometry().left() > reopened.centralWidget()->geometry().right());
        QCOMPARE(reopened.size(), enlarged);
        QCOMPARE(dock->width(), dockWidth);
    }

    void reopeningKeepsTheSelectedRightToolTab_data() {
        QTest::addColumn<bool>("agentsFirst");
        QTest::addColumn<bool>("savedGeometry");
        QTest::newRow("Agents in front") << true << true;
        QTest::newRow("Project in front") << false << true;
        QTest::newRow("layout without window geometry") << true << false;
    }

    void reopeningKeepsTheSelectedRightToolTab() {
        QFETCH(bool, agentsFirst);
        QFETCH(bool, savedGeometry);
        int tabWidth = 0;
        {
            je::MainWindow window;
            window.startWith(project_.path());
            auto* agents = window.findChild<QDockWidget*>("AgentsDock");
            auto* project = window.findChild<QDockWidget*>("ProjectDock");
            QVERIFY(agents && project);
            // 顯示前先分組，兩次開啟的視窗才有相同的最小寬度。
            // Group before showing so both launches have the same minimum window width.
            window.addDockWidget(Qt::RightDockWidgetArea, project);
            window.tabifyDockWidget(project, agents);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto* selected = agentsFirst ? agents : project;
            selected->raise();
            window.resizeDocks({selected}, {window.width() / 2}, Qt::Horizontal);
            QCoreApplication::processEvents();
            QVERIFY(!selected->visibleRegion().isEmpty());
            tabWidth = selected->width();
            QVERIFY(window.close());
        }
        if (!savedGeometry) {
            je::openSettings()->remove(je::settings_keys::kWindowGeometry);
        }
        je::MainWindow reopened;
        reopened.startWith(project_.path());
        reopened.show();
        QVERIFY(QTest::qWaitForWindowExposed(&reopened));
        auto* agents = reopened.findChild<QDockWidget*>("AgentsDock");
        auto* project = reopened.findChild<QDockWidget*>("ProjectDock");
        QVERIFY(agents && project);
        QCOMPARE(reopened.dockWidgetArea(agents), Qt::RightDockWidgetArea);
        QVERIFY(reopened.tabifiedDockWidgets(project).contains(agents));
        QCOMPARE(!agents->visibleRegion().isEmpty(), agentsFirst);
        QCOMPARE(!project->visibleRegion().isEmpty(), !agentsFirst);
        QCOMPARE((agentsFirst ? agents : project)->width(), tabWidth);
    }

    void agentsKeepTheirProjectPositionRegardlessOfWindowCloseOrder_data() {
        QTest::addColumn<bool>("closeFloatingLast");
        QTest::newRow("docked project closes first") << true;
        QTest::newRow("floating project closes first") << false;
    }

    void agentsKeepTheirProjectPositionRegardlessOfWindowCloseOrder() {
        QFETCH(bool, closeFloatingLast);
        QTemporaryDir other;
        const RestoreWorkingDirectory restore;
        QVERIFY(other.isValid());
        {
            je::MainWindow first;
            first.startWith(project_.path());
            first.show();
            auto* dock = first.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock);
            dock->setFloating(true);
            std::unique_ptr<je::MainWindow> second(first.openProjectWindow(other.path()));
            second->setAttribute(Qt::WA_DeleteOnClose, false);
            auto* floating = second->findChild<QDockWidget*>("AgentsDock");
            QVERIFY(floating && floating->isFloating());
            dock->setFloating(false);
            first.addDockWidget(Qt::BottomDockWidgetArea, dock);
            QVERIFY(dock->isVisible() && !dock->isFloating());
            QVERIFY(closeFloatingLast ? first.close() : second->close());
            QVERIFY(closeFloatingLast ? second->close() : first.close());
        }
        {
            je::MainWindow reopened;
            reopened.startWith(project_.path());
            reopened.show();
            auto* dock = reopened.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock && dock->isVisible() && !dock->isFloating());
            QCOMPARE(reopened.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
            QVERIFY(reopened.close());
        }
        je::MainWindow reopened;
        reopened.startWith(other.path());
        reopened.show();
        auto* dock = reopened.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isVisible() && dock->isFloating());
        auto* redock = dock->findChild<QToolButton*>("floatTool");
        QVERIFY(redock);
        redock->click();
        QVERIFY(!dock->isFloating());
        QCOMPARE(reopened.dockWidgetArea(dock), Qt::RightDockWidgetArea);
    }

    void openingFromWelcomeKeepsAgentsDocked_data() {
        QTest::addColumn<bool>("restart");
        QTest::addColumn<bool>("redockFirst");
        QTest::newRow("same window") << false << false;
        QTest::newRow("new session") << true << false;
        QTest::newRow("docked on welcome") << true << true;
    }

    void openingFromWelcomeKeepsAgentsDocked() {
        QFETCH(bool, restart);
        QFETCH(bool, redockFirst);
        QTemporaryDir other;
        const RestoreWorkingDirectory restore;
        QVERIFY(other.isValid());
        auto window = std::make_unique<je::MainWindow>();
        window->startWith(project_.path());
        window->show();
        window->openProject(other.path());
        auto* dock = window->findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock);
        window->addDockWidget(Qt::BottomDockWidgetArea, dock);
        dock->setFloating(true);
        QVERIFY(triggerCommand(*window, "Close Project"));
        if (restart) {
            QVERIFY(window->close());
            window.reset();
            window = std::make_unique<je::MainWindow>();
            window->startWith(QString());
            window->show();
        }
        if (redockFirst) {
            QVERIFY(triggerCommand(*window, "Agents"));
            dock = window->findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock && dock->isFloating());
            dock->setFloating(false);
            QVERIFY(dock->isVisible());
        }
        FloatingAgentShows floating;
        window->openProject(project_.path());
        QCoreApplication::processEvents();
        dock = window->findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isVisible() && !dock->isFloating());
        QCOMPARE(window->dockWidgetArea(dock), Qt::RightDockWidgetArea);
        QVERIFY(!floating.seen);
        QVERIFY(window->close());
    }

    void maximizingAToolKeepsTheNewAgentsDockPosition() {
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            auto* dock = window.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock);
            dock->setFloating(true);
            QVERIFY(window.close());
        }
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            auto* dock = window.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock && dock->isFloating());
            dock->setFloating(false);
            window.addDockWidget(Qt::BottomDockWidgetArea, dock);
            QVERIFY(triggerCommand(window, "Maximize Tool Window"));
            QVERIFY(!dock->isFloating());
            QVERIFY(window.close());
        }
        je::MainWindow reopened;
        reopened.startWith(project_.path());
        reopened.show();
        auto* dock = reopened.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isVisible() && !dock->isFloating());
        QCOMPARE(reopened.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
    }

    void leavingATemporaryLayoutKeepsAgentsInTheCurrentProject_data() {
        QTest::addColumn<QString>("command");
        QTest::addColumn<bool>("closeInMode");
        QTest::newRow("close in focus mode") << QString("Toggle Distraction Free Mode") << true;
        QTest::newRow("leave Zen mode") << QString("Toggle Zen Mode") << false;
        QTest::newRow("restore tool size") << QString("Maximize Tool Window") << false;
    }

    void leavingATemporaryLayoutKeepsAgentsInTheCurrentProject() {
        QFETCH(QString, command);
        QFETCH(bool, closeInMode);
        QTemporaryDir other;
        const RestoreWorkingDirectory restore;
        QVERIFY(other.isValid());
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            auto* dock = window.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock);
            window.addDockWidget(Qt::BottomDockWidgetArea, dock);
            window.openProject(other.path());
            window.addDockWidget(Qt::RightDockWidgetArea, dock);
            if (command != "Maximize Tool Window") {
                dock->setFloating(true);
            }
            QVERIFY(triggerCommand(window, command));
            window.openProject(project_.path());
            QVERIFY(!dock->isFloating());
            QCOMPARE(window.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
            if (!closeInMode) {
                QVERIFY(triggerCommand(window, command));
                QVERIFY(dock->isVisible() && !dock->isFloating());
                QCOMPARE(window.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
            }
            QVERIFY(window.close());
        }
        je::MainWindow reopened;
        reopened.startWith(project_.path());
        reopened.show();
        auto* dock = reopened.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isVisible() && !dock->isFloating());
        QCOMPARE(reopened.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
    }

    void aLayoutResetReopensClosedAgentsOnTheDefaultSide() {
        {
            je::MainWindow window;
            window.startWith(project_.path());
            window.show();
            auto* dock = window.findChild<QDockWidget*>("AgentsDock");
            QVERIFY(dock);
            dock->setFloating(true);
            dock->hide();
            QVERIFY(window.close());
        }
        je::MainWindow window;
        window.startWith(project_.path());
        window.show();
        QVERIFY(!window.findChild<QDockWidget*>("AgentsDock"));
        QVERIFY(triggerCommand(window, "Restore Default Layout"));
        auto* dock = window.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isVisible() && !dock->isFloating());
        QCOMPARE(window.dockWidgetArea(dock), Qt::RightDockWidgetArea);
    }

    void anOlderLayoutRestoresOnlyVisibleAgentsAsFloating_data() {
        QTest::addColumn<bool>("inEditor");
        QTest::newRow("in an editor tab") << true;
        QTest::newRow("in a floating tool window") << false;
    }

    void anOlderLayoutRestoresOnlyVisibleAgentsAsFloating() {
        QFETCH(bool, inEditor);
        {
            QMainWindow old;
            auto* dock = new QDockWidget(&old);
            dock->setObjectName("AgentsDock");
            old.addDockWidget(Qt::BottomDockWidgetArea, dock);
            old.show();
            dock->setFloating(true);
            dock->setVisible(!inEditor);
            // 舊版的編輯器分頁仍算開啟，只有空的停駐窗藏起來。
            // Older versions counted the editor tab as open while hiding the empty dock.
            auto settings = je::openSettings();
            settings->setValue(je::settings_keys::kAgentsOpen, true);
            settings->setValue(je::settings_keys::kWindowState, old.saveState());
        }
        je::MainWindow window;
        window.startWith(project_.path());
        window.show();
        auto* dock = window.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->isVisible());
        QCOMPARE(dock->isFloating(), !inEditor);
        QCOMPARE(window.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
    }

    void agentsFitBesideUsageWhenDockedAcrossTheBottom() {
        je::MainWindow window;
        window.startWith(project_.path());
        window.resize(1400, 900);
        window.show();
        auto* dock = window.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->widget());
        auto* panel = dock->widget();
        auto* pages = panel->findChild<QTabWidget*>("agentPages");
        auto* usage = panel->findChild<QWidget*>("agentUsage");
        auto* message = panel->findChild<QLineEdit*>("agentMessage");
        auto* button = panel->findChild<QToolButton*>("agentStart");
        QVERIFY(pages && usage && message && button);
        const auto bounds = [panel](QWidget* part) { return QRect(part->mapTo(panel, QPoint()), part->size()); };
        window.addDockWidget(Qt::BottomDockWidgetArea, dock);
        window.resizeDocks({dock}, {220}, Qt::Vertical);
        QCoreApplication::processEvents();
        QVERIFY(message->height() >= message->minimumSizeHint().height());
        QVERIFY(button->height() >= button->minimumSizeHint().height());
        QVERIFY(bounds(pages).right() < bounds(usage).left());

        window.addDockWidget(Qt::RightDockWidgetArea, dock);
        window.resizeDocks({dock}, {240}, Qt::Horizontal);
        QTRY_VERIFY(bounds(pages).bottom() < bounds(usage).top());
        auto* send = panel->findChild<QToolButton*>("agentSend");
        QVERIFY(send && panel->rect().contains(bounds(send)));
        QVERIFY(!dock->isFloating());
    }

    void shortAgentsDocksCanScrollToTheMessageField() {
        je::MainWindow window;
        window.startWith(project_.path());
        window.resize(1400, 900);
        window.show();
        auto* dock = window.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock && dock->widget());
        window.addDockWidget(Qt::BottomDockWidgetArea, dock);
        window.resizeDocks({dock}, {130}, Qt::Vertical);
        QCoreApplication::processEvents();
        auto* message = dock->findChild<QLineEdit*>("agentMessage");
        QVERIFY(message && message->height() >= message->minimumSizeHint().height());
        auto* scroll = dock->findChild<QScrollArea*>();
        QVERIFY(scroll && scroll->verticalScrollBar()->maximum() > 0);
        scroll->ensureWidgetVisible(message, 0, 0);
        QTRY_VERIFY(scroll->viewport()->rect().contains(message->mapTo(scroll->viewport(), message->rect().center())));
    }

    void wrappedPriceNotesLeaveRoomForTheUsageList() {
        je::MainWindow window;
        window.startWith(project_.path());
        window.resize(1400, 900);
        window.show();
        auto* dock = window.findChild<QDockWidget*>("AgentsDock");
        QVERIFY(dock);
        window.addDockWidget(Qt::BottomDockWidgetArea, dock);
        window.resizeDocks({dock}, {130}, Qt::Vertical);
        QTest::qWait(kSettleMs);
        auto* prices = dock->findChild<QLabel*>("usagePrices");
        auto* list = dock->findChild<QWidget*>("usageList");
        QVERIFY(prices && list);
        // 模擬翻譯較長的價格說明 / Simulate a longer translation of the pricing note.
        prices->setText(QStringLiteral("Model prices vary by provider. ").repeated(12));
        QCoreApplication::processEvents();
        QTRY_VERIFY(prices->height() >= prices->heightForWidth(prices->width()) &&
                    list->height() >= list->minimumSizeHint().height());
    }

    void aWidePageDoesNotStretchTheWindow() {
        QMainWindow window;
        window.setCentralWidget(new QWidget);
        je::ToolWindows tools(&window);
        auto* wide = new QLabel("wide");
        wide->setMinimumWidth(3000);
        tools.addPanel("assistant", wide, "AI Assistant");
        window.resize(1000, 600);
        window.show();
        tools.reveal(wide);
        QCoreApplication::processEvents();
        QCOMPARE(window.width(), 1000);
        QVERIFY(tools.homeOf(wide)->width() < 600);
    }

    void nothingFloatsOverTheWindowsCorner() {
        je::MainWindow window;
        window.startWith(QString());
        window.show();
        QCoreApplication::processEvents();
        // 還沒加進任何版面的面板會浮在 (0, 0) / A panel that joined no layout yet would float at (0, 0).
        for (const QWidget* child : window.findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
            const bool placed = child == window.menuBar() || child == window.centralWidget() || child == window.statusBar()
                                || qobject_cast<const QToolBar*>(child) != nullptr || qobject_cast<const QDockWidget*>(child) != nullptr;
            const bool inside = window.rect().intersects(child->geometry());
            QVERIFY2(placed || child->isHidden() || child->isWindow() || !inside, child->metaObject()->className());
        }
    }

    void aLayoutSavedBeforeTheStripesStillShowsThem() {
        {
            // 舊版的工具列與停駐窗，名稱相同但沒有右側圖示列 / The older version's bars and docks: the same names, but no right-hand
            // stripe.
            QMainWindow old;
            auto* run = new QToolBar(&old);
            run->setObjectName("RunToolbar");
            old.addToolBar(Qt::TopToolBarArea, run);
            auto* activity = new QToolBar(&old);
            activity->setObjectName("ActivityBar");
            old.addToolBar(Qt::LeftToolBarArea, activity);
            for (const char* name : {"ProjectDock", "ToolsDock"}) {
                auto* dock = new QDockWidget(&old);
                dock->setObjectName(name);
                old.addDockWidget(name == QByteArray("ProjectDock") ? Qt::LeftDockWidgetArea : Qt::BottomDockWidgetArea, dock);
            }
            old.resize(1200, 800);
            old.show();
            je::openSettings()->setValue(je::settings_keys::kWindowState, old.saveState());
        }
        je::MainWindow window;
        window.startWith(project_.path());
        window.resize(1200, 800);
        window.show();
        auto* right = window.findChild<QToolBar*>("RightActivityBar");
        QTRY_VERIFY(right->isVisible());
        QCOMPARE(window.toolBarArea(right), Qt::RightToolBarArea);
        QTRY_COMPARE(right->geometry().right(), window.width() - 1);
        QVERIFY(window.findChild<QToolBar*>("RunToolbar")->isVisible());
        QVERIFY(window.findChild<QToolBar*>("ActivityBar")->isVisible());
    }

    void restoringAStackKeepsAllTabsAndTheFrontSelection() {
        {
            // 舊版把這三個停駐窗疊成分頁，關閉時「專案」在最上層 / The older version stacked these docks as tabs, with Project in
            // front when it closed.
            QMainWindow old;
            QDockWidget* first = nullptr;
            for (const char* name : {"ProjectDock", "CommitDock", "StructureDock"}) {
                auto* dock = new QDockWidget(&old);
                dock->setObjectName(name);
                old.addDockWidget(Qt::LeftDockWidgetArea, dock);
                if (first == nullptr) {
                    first = dock;
                } else {
                    old.tabifyDockWidget(first, dock);
                }
            }
            old.resize(1200, 800);
            old.show();
            first->raise();
            QCoreApplication::processEvents();
            je::openSettings()->setValue(je::settings_keys::kWindowState, old.saveState());
        }
        je::MainWindow window;
        window.startWith(project_.path());
        window.show();
        QCoreApplication::processEvents();
        auto* project = window.findChild<QDockWidget*>("ProjectDock");
        auto* commit = window.findChild<QDockWidget*>("CommitDock");
        auto* structure = window.findChild<QDockWidget*>("StructureDock");
        QVERIFY(project && commit && structure);
        QTRY_VERIFY(!project->visibleRegion().isEmpty());
        QVERIFY(window.tabifiedDockWidgets(project).contains(commit));
        QVERIFY(window.tabifiedDockWidgets(project).contains(structure));
        QVERIFY(!commit->isHidden() && !structure->isHidden());
        window.findChild<QToolButton*>("tool.commit")->click();
        QTRY_VERIFY(!commit->visibleRegion().isEmpty());
        QVERIFY(!project->isHidden());
        auto* projectAction = window.findChild<je::ToolDock*>("ProjectDock")->menuAction();
        QCOMPARE(projectAction->shortcut(), QKeySequence("Alt+1"));
        projectAction->trigger();
        QTRY_VERIFY(!project->visibleRegion().isEmpty());
        QVERIFY(!commit->isHidden());
    }

    void aStatusMessageIsNotDrawnOverTheBranch() {
        if (QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("git is not on PATH");
        }
        QTemporaryDir repository;
        const auto git = [&repository](const QStringList& arguments) {
            QProcess process;
            process.setWorkingDirectory(repository.path());
            process.start("git", arguments);
            return process.waitForFinished() && process.exitCode() == 0;
        };
        QVERIFY(git({"init", "-q", "-b", "first"}));
        je::MainWindow window;
        window.startWith(repository.path());
        window.show();
        auto* integration = window.findChild<je::GitIntegration*>();
        QVERIFY(integration);
        auto* branch = qobject_cast<QToolButton*>(integration->statusWidget());
        QTRY_VERIFY(branch->text() == "first");
        window.statusBar()->clearMessage();
        QTRY_VERIFY(branch->isVisible());
        window.statusBar()->showMessage("Committed");
        QVERIFY(!branch->isVisible());
        // 提交之後會重新讀取狀態 / A commit is followed by reading the status again.
        QVERIFY(git({"symbolic-ref", "HEAD", "refs/heads/second"}));
        integration->repository()->scheduleRefresh();
        QTRY_VERIFY(branch->text() == "second");
        QVERIFY(!branch->isVisible());
        window.statusBar()->clearMessage();
        QVERIFY(branch->isVisible());
        QDir::setCurrent(QDir::rootPath());
    }

    void theMainMenuFoldsIntoTheHeader() {
        je::MainWindow window;
        window.startWith(project_.path());
        window.show();
        auto* menu = qobject_cast<je::MainMenuBar*>(window.menuBar());
        QVERIFY(menu && menu->isFolded());
        QVERIFY(menu->isVisible());
        QCOMPARE(menu->height(), 0);
        menu->openFirstMenu();
        QVERIFY(menu->height() > 0);
        QTRY_VERIFY(QApplication::activePopupWidget());
        QApplication::activePopupWidget()->close();
        menu->clearFocus();
        QTRY_COMPARE(menu->height(), 0);
        je::MainMenuBar::setSeparateRow(true);
        QVERIFY(!menu->isFolded());
        QTRY_VERIFY(menu->height() > 0);
        je::MainMenuBar::setSeparateRow(false);
        QTRY_COMPARE(menu->height(), 0);
    }

    void theOpenMainMenuLeavesTheRunControlsInSight() {
        je::MainWindow window;
        window.startWith(project_.path());
        window.show();
        auto* menu = qobject_cast<je::MainMenuBar*>(window.menuBar());
        auto* header = window.findChild<QToolBar*>("RunToolbar");
        QVERIFY(menu && header);
        for (const int width : {1400, 900}) {
            window.resize(width, 700);
            QCoreApplication::processEvents();
            menu->openFirstMenu();
            QTRY_VERIFY(QApplication::activePopupWidget());
            QCOMPARE(menu->height(), header->height());
            const auto* selector = header->findChild<QComboBox*>();
            QVERIFY(selector && selector->isVisible());
            QCOMPARE(menu->geometry().right() + 1, selector->mapTo(&window, QPoint()).x());
            for (const QAction* action : header->actions()) {
                if (action->icon().isNull() || action->text() == "Main Menu") {
                    continue;
                }
                const QWidget* button = header->widgetForAction(const_cast<QAction*>(action));
                QVERIFY2(!menu->geometry().contains(button->mapTo(&window, button->rect().center())), qPrintable(action->text()));
            }
            closeMenu(menu);
        }
    }

    void movingTheMouseKeepsTheOpenMenuOpen() {
        je::MainWindow window;
        window.startWith(project_.path());
        window.show();
        auto* menu = qobject_cast<je::MainMenuBar*>(window.menuBar());
        menu->openFirstMenu();
        QTRY_VERIFY(QApplication::activePopupWidget());
        EventCounter closings(QApplication::activePopupWidget(), QEvent::Hide);
        const QPoint title = menu->actionGeometry(menu->actions().constFirst()).center();
        for (int step = 0; step < 10; ++step) {
            const QPoint at = title + QPoint(step % 3, 0);
            QMouseEvent move(QEvent::MouseMove, at, menu->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(menu, &move);
            QTest::qWait(10);
        }
        QCOMPARE(closings.count, 0);
        QCOMPARE(menu->activeAction(), menu->actions().constFirst());
        closeMenu(menu);
    }

    void aMnemonicOpensItsMenuEveryTime() {
        if (!hasMnemonics()) {
            QSKIP("This platform has no mnemonics");
        }
        je::MainWindow window;
        window.startWith(project_.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto* menu = qobject_cast<je::MainMenuBar*>(window.menuBar());
        QMenu* edit = menu->actions().at(1)->menu();
        for (int time = 0; time < 2; ++time) {
            QTest::keyClick(&window, Qt::Key_E, Qt::AltModifier);
            QTRY_VERIFY(edit->isVisible());
            closeMenu(menu);
        }
    }

    // 窄視窗放不下的選單收進 »，仍然用鍵盤打得開 / Menus a narrow window has no room for go behind » and still open by key.
    void menusWithoutRoomStillOpen() {
        je::MainWindow window;
        window.startWith(project_.path());
        window.resize(700, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto* menu = qobject_cast<je::MainMenuBar*>(window.menuBar());
        // 窄字型在同樣寬度下可能放得下全部選單。用展開所需的寬度製造溢位。
        // Narrow fonts can fit every menu at this window size. Force overflow relative to the unfolded bar.
        menu->setMaximumWidth(menu->QMenuBar::sizeHint().width() / 2);
        QMenu* help = menu->actions().constLast()->menu();
        QVERIFY(help);
        menu->openFirstMenu();
        QTRY_VERIFY(QApplication::activePopupWidget());
        auto* more = menu->findChild<QToolButton*>("qt_menubar_ext_button");
        QVERIFY(more && more->isVisible());
        QVERIFY(more->geometry().right() <= menu->width());
        QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Left);
        QTRY_VERIFY(help->isVisible());
        closeMenu(menu);
        if (hasMnemonics()) {
            QTest::keyClick(&window, Qt::Key_H, Qt::AltModifier);
            QTRY_VERIFY(help->isVisible());
            closeMenu(menu);
        }
    }

    void theOpenMainMenuComesToRest() {
        je::MainWindow window;
        window.startWith(project_.path());
        window.show();
        auto* menu = qobject_cast<je::MainMenuBar*>(window.menuBar());
        menu->openFirstMenu();
        QTRY_VERIFY(QApplication::activePopupWidget());
        // 電腦很忙時，啟動的工作會晚一點才做完；要抓的是永遠停不下來的排版
        // On a busy computer the work of starting ends later. What must not happen is a layout that never comes to rest.
        const auto layoutsInAWhile = [&window] {
            EventCounter layouts(&window, QEvent::LayoutRequest);
            QTest::qWait(kSettleMs);
            return layouts.count;
        };
        QTRY_VERIFY_WITH_TIMEOUT(layoutsInAWhile() <= kFewLayouts, kRestMs);
        // 主視窗重新排版時選單列留在原位 / A relayout of the main window leaves the bar in place.
        const QRect place = menu->geometry();
        window.layout()->invalidate();
        window.layout()->activate();
        QCOMPARE(menu->geometry(), place);
        closeMenu(menu);
    }

    void theWelcomeScreenKeepsTheMenuInReach() {
        je::MainWindow window;
        window.startWith(QString());
        window.show();
        auto* menu = qobject_cast<je::MainMenuBar*>(window.menuBar());
        QVERIFY(!window.findChild<QToolBar*>("RunToolbar")->isVisible());
        QVERIFY(!menu->isFolded());
        QTRY_VERIFY(menu->height() > 0);
        window.openProject(project_.path());
        QTRY_VERIFY(menu->isFolded());
    }

    void theFindBarSitsBetweenTheTabsAndThePage() {
        QTabWidget tabs;
        auto* editor = new je::CodeEditor(&tabs);
        editor->setPlainText("one two one\n");
        tabs.addTab(editor, "a");
        je::FindBar bar(&tabs);
        tabs.resize(700, 400);
        tabs.show();
        auto* pages = tabs.findChild<QStackedWidget*>();
        const int before = pages->y();
        bar.setEditor(editor);
        bar.showBar(false);
        QTRY_VERIFY(pages->y() > before);
        QCOMPARE(bar.y(), before);
        QCOMPARE(bar.geometry().bottom() + 1, pages->y());
        tabs.resize(500, 300);
        QTRY_COMPARE(bar.width(), pages->width());
        QCOMPARE(bar.geometry().bottom() + 1, pages->y());
        // 顯示目前是第幾個 / It tells which match is selected.
        bar.findChild<QLineEdit*>("findText")->setText("one");
        bar.findNext(false);
        auto* count = bar.findChild<QLabel*>("findCount");
        QTRY_VERIFY(count->text().endsWith("/ 2"));
        bar.hide();
        QTRY_COMPARE(pages->y(), before);
    }

    void anEmptyListExplainsItself() {
        QListWidget list;
        auto* hint = je::EmptyHint::over(&list, "Nothing yet");
        list.resize(300, 200);
        list.show();
        QTRY_VERIFY(hint->isVisible());
        QCOMPARE(hint->size(), list.viewport()->size());
        list.addItem("one");
        QVERIFY(!hint->isVisible());
        // 清空後立刻填回不會閃出提示 / Clearing and refilling at once never flashes the hint.
        list.clear();
        QVERIFY(!hint->isVisible());
        list.addItem("two");
        QTest::qWait(250);
        QVERIFY(!hint->isVisible());
        QTabWidget tabs;
        auto* tabHint = je::EmptyHint::over(&tabs, "No tabs");
        tabs.show();
        QTRY_VERIFY(tabHint->isVisible());
        tabs.addTab(new QLabel("page"), "page");
        QVERIFY(!tabHint->isVisible());
    }

private:
    QTemporaryDir config_;
    QTemporaryDir project_;
};

QTEST_MAIN(TestToolWindows)
#include "test_tool_windows.moc"
