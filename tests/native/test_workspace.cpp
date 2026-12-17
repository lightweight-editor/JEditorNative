#include "core/Settings.h"
#include "ui/MainWindow.h"
#include "ui/WelcomePage.h"

#include <QDockWidget>
#include <QLineEdit>
#include <QTabWidget>
#include <QToolBar>
#include <QTemporaryDir>
#include <QtTest>

class TestWorkspace : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void openFirstMatchingProject() {
        je::WelcomePage page;
        page.refresh();
        auto* search = page.findChild<QLineEdit*>();
        QVERIFY(search);
        QVERIFY(search->isHidden());
        const QStringList roots{config_.filePath("alpha"), config_.filePath("beta")};
        for (const auto& root : roots) {
            QVERIFY(QDir().mkpath(root));
        }
        je::openSettings()->setValue(je::settings_keys::kRecentProjects, roots);
        page.refresh();
        QVERIFY(!search->isHidden());
        QSignalSpy opened(&page, &je::WelcomePage::openProjectRequested);
        search->setText("missing-project");
        QTest::keyClick(search, Qt::Key_Return);
        QVERIFY(opened.isEmpty());
        search->setText("BETA");
        QTest::keyClick(search, Qt::Key_Return);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.first().first().toString(), roots.last());
    }

    void workspaceFollowsTabsAndRestoresPanels() {
        const QString original = QDir::currentPath();
        QTemporaryDir project;
        QVERIFY(project.isValid());
        je::MainWindow window;
        window.startWith(project.path());
        window.show();
        auto* panel = window.findChild<QDockWidget*>("ToolsDock");
        auto* shortcuts = window.findChild<QWidget*>("WorkspaceShortcuts");
        QVERIFY(panel && shortcuts);
        auto* rail = window.findChild<QToolBar*>("ActivityBar");
        QVERIFY(rail && rail->isVisible());
        for (QAction* action : rail->actions()) {
            if (!action->icon().isNull()) {
                const QImage image = action->icon().pixmap(24).toImage();
                QVERIFY(!image.isNull());
                QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
            }
        }
        QVERIFY(!panel->isVisible());
        QVERIFY(shortcuts->isVisible());
        panel->toggleViewAction()->trigger();
        QVERIFY(panel->isVisible());
        je::openSettings()->setValue(je::settings_keys::kWindowState, window.saveState());
        const QString path = project.filePath("notes.txt");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QVERIFY(window.openFile(path));
        QVERIFY(!shortcuts->isVisible());
        auto* tabs = qobject_cast<QTabWidget*>(shortcuts->parentWidget());
        QVERIFY(tabs);
        emit tabs->tabCloseRequested(0);
        QVERIFY(shortcuts->isVisible());
        je::MainWindow restored;
        restored.startWith(project.path());
        restored.show();
        QVERIFY(restored.findChild<QDockWidget*>("ToolsDock")->isVisible());
        QVERIFY(QDir::setCurrent(original));
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestWorkspace)
#include "test_workspace.moc"
