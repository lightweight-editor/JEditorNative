// View › Appearance 的模式：專注、簡報、禪與全螢幕。進入時收起工具視窗與各個列，離開時照原樣還原；
// 換模式一定先還原；關閉視窗時存下的是平常的版面。
// The View › Appearance modes: Distraction Free, Presentation, Zen and Full Screen. Entering hides the
// tool windows and bars and leaving restores them exactly; switching modes always restores first; closing
// the window saves the ordinary layout.

#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"

#include <QAction>
#include <QDockWidget>
#include <QFile>
#include <QMenuBar>
#include <QProcess>
#include <QScopeGuard>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolBar>
#include <QtTest>

namespace {

// 視窗上跟模式有關的狀態 / The window state the modes touch.
struct Chrome {
    bool projectDock = false;
    bool statusBar = false;
    bool activityBar = false;
    bool tabBar = false;
    bool menuBar = false;
    int gutter = 0;
    int pointSize = 0;
    bool fullScreen = false;

    bool operator==(const Chrome&) const = default;

    QString describe() const {
        return QStringLiteral("project=%1 status=%2 activity=%3 tabs=%4 menu=%5 gutter=%6 font=%7 full=%8")
            .arg(projectDock).arg(statusBar).arg(activityBar).arg(tabBar).arg(menuBar).arg(gutter).arg(pointSize).arg(fullScreen);
    }
};

je::CodeEditor* editorOf(const je::MainWindow& window) {
    auto* tabs = window.findChild<QTabWidget*>("EditorTabs");
    return tabs != nullptr ? qobject_cast<je::CodeEditor*>(tabs->currentWidget()) : nullptr;
}

Chrome chromeOf(const je::MainWindow& window) {
    QCoreApplication::processEvents();
    Chrome chrome;
    chrome.projectDock = window.findChild<QDockWidget*>("ProjectDock")->isVisible();
    chrome.statusBar = window.statusBar()->isVisible();
    chrome.activityBar = window.findChild<QToolBar*>("ActivityBar")->isVisible();
    chrome.tabBar = window.findChild<QTabWidget*>("EditorTabs")->tabBar()->isVisible();
    chrome.menuBar = window.menuBar()->isVisible();
    if (const je::CodeEditor* editor = editorOf(window)) {
        chrome.gutter = editor->gutter()->width();
        chrome.pointSize = editor->font().pointSize();
    }
    chrome.fullScreen = window.isFullScreen();
    return chrome;
}

QAction* modeAction(const je::MainWindow& window, const char* name) {
    return window.findChild<QAction*>(QLatin1StringView(name));
}

}  // namespace

class TestViewModes : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        QVERIFY(project_.isValid());
        QFile file(project_.filePath("notes.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("first line\nsecond line\n");
    }

    void cleanupTestCase() {
        // 視窗關閉後，讓應用程式回收已取消的 Git 查詢。
        // Let the application reap cancelled Git queries after the last window closes.
        QTRY_VERIFY(qApp->findChildren<QProcess*>(Qt::FindDirectChildrenOnly).isEmpty());
    }

    void everyModeRestoresTheLayout_data() {
        QTest::addColumn<QString>("action");
        QTest::addColumn<bool>("hidesChrome");
        QTest::addColumn<bool>("fullScreen");
        QTest::addColumn<bool>("largerFont");
        QTest::newRow("distraction free") << "viewModeDistractionFree" << true << false << false;
        QTest::newRow("presentation") << "viewModePresentation" << true << true << true;
        QTest::newRow("zen") << "viewModeZen" << true << true << false;
        QTest::newRow("full screen") << "viewModeFullScreen" << false << true << false;
    }

    void everyModeRestoresTheLayout() {
        QFETCH(QString, action);
        QFETCH(bool, hidesChrome);
        QFETCH(bool, fullScreen);
        QFETCH(bool, largerFont);
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        je::MainWindow window;
        QVERIFY(openProject(window));
        const Chrome before = chromeOf(window);
        QVERIFY2(before.projectDock && before.statusBar && before.activityBar && before.tabBar && !before.fullScreen,
                 qPrintable(before.describe()));
        QAction* toggle = modeAction(window, action.toUtf8().constData());
        QVERIFY(toggle);
        toggle->trigger();
        QVERIFY(toggle->isChecked());
        const Chrome during = chromeOf(window);
        QCOMPARE(during.fullScreen, fullScreen);
        QVERIFY(during.menuBar);
        QCOMPARE(!during.projectDock, hidesChrome);
        QCOMPARE(!during.statusBar, hidesChrome);
        QCOMPARE(!during.activityBar, hidesChrome);
        QCOMPARE(!during.tabBar, hidesChrome);
        // 專注類的模式關掉行號，行號區變窄（簡報模式的大字型會把留白也放大，不比）
        // The chrome-hiding modes turn line numbers off, so the gutter narrows (not compared under
        // Presentation, whose large font also widens the padding).
        if (!largerFont) {
            QCOMPARE(during.gutter < before.gutter, hidesChrome);
        }
        QCOMPARE(during.pointSize > before.pointSize, largerFont);
        toggle->trigger();
        QVERIFY(!toggle->isChecked());
        const Chrome after = chromeOf(window);
        QVERIFY2(after == before, qPrintable(before.describe() + QStringLiteral(" / ") + after.describe()));
        QCOMPARE(je::ThemeManager::instance().zoom(), 0);
    }

    void switchingModesRestoresBeforeEntering() {
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        je::MainWindow window;
        QVERIFY(openProject(window));
        const Chrome before = chromeOf(window);
        QAction* distraction = modeAction(window, "viewModeDistractionFree");
        QAction* presentation = modeAction(window, "viewModePresentation");
        QAction* full = modeAction(window, "viewModeFullScreen");
        QVERIFY(distraction && presentation && full);
        distraction->trigger();
        presentation->trigger();
        QVERIFY(!distraction->isChecked());
        QVERIFY(presentation->isChecked());
        Chrome during = chromeOf(window);
        QVERIFY(during.fullScreen && !during.statusBar && !during.projectDock);
        QVERIFY(during.pointSize > before.pointSize);
        // 從簡報換成全螢幕：字型與各個列回來，只留全螢幕 / From Presentation to Full Screen: the font and bars
        // come back, only full screen stays.
        full->trigger();
        QVERIFY(!presentation->isChecked());
        QVERIFY(full->isChecked());
        during = chromeOf(window);
        QVERIFY(during.fullScreen);
        QCOMPARE(during.pointSize, before.pointSize);
        QVERIFY(during.statusBar && during.activityBar && during.projectDock && during.tabBar);
        full->trigger();
        const Chrome after = chromeOf(window);
        QVERIFY2(after == before, qPrintable(before.describe() + QStringLiteral(" / ") + after.describe()));
    }

    void newTabsStayBareUntilTheModeEnds() {
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        je::MainWindow window;
        QVERIFY(openProject(window));
        QFile second(project_.filePath("second.txt"));
        QVERIFY(second.open(QIODevice::WriteOnly));
        second.write("more\n");
        second.close();
        const int gutter = chromeOf(window).gutter;
        QAction* zen = modeAction(window, "viewModeZen");
        QVERIFY(zen);
        zen->trigger();
        const int bare = chromeOf(window).gutter;
        QVERIFY(bare < gutter);
        QVERIFY(window.openFile(second.fileName()));
        QTRY_COMPARE(chromeOf(window).gutter, bare);
        QVERIFY(!chromeOf(window).tabBar);
        zen->trigger();
        const Chrome after = chromeOf(window);
        QCOMPARE(after.gutter, gutter);
        QVERIFY(after.tabBar && after.statusBar && !after.fullScreen);
    }

    void closingInAModeSavesTheOrdinaryLayout() {
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        {
            je::MainWindow window;
            QVERIFY(openProject(window));
            modeAction(window, "viewModeZen")->trigger();
            QVERIFY(window.isFullScreen());
            QVERIFY(window.close());
        }
        je::MainWindow reopened;
        QVERIFY(openProject(reopened));
        const Chrome chrome = chromeOf(reopened);
        QVERIFY2(chrome.activityBar && chrome.projectDock && chrome.statusBar && !chrome.fullScreen,
                 qPrintable(chrome.describe()));
    }

private:
    bool openProject(je::MainWindow& window) {
        window.startWith(project_.filePath("notes.txt"));
        window.show();
        if (!QTest::qWaitForWindowExposed(&window) || editorOf(window) == nullptr) {
            return false;
        }
        auto* dock = window.findChild<QDockWidget*>("ProjectDock");
        dock->show();
        return QTest::qWaitFor([dock] { return dock->isVisible(); });
    }

    QTemporaryDir config_;
    QTemporaryDir project_;
};

QTEST_MAIN(TestViewModes)
#include "test_view_modes.moc"
