#include "core/BackgroundTasks.h"
#include "core/Settings.h"
#include "core/ScratchFiles.h"
#include "core/FileIndex.h"
#include "ui/SearchPanel.h"
#include "ui/QuickOpenDialog.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/RefactorIntegration.h"
#include "ui/WelcomePage.h"
#include "ui/RunPanel.h"
#include "ui/TestsPanel.h"

#include <QTreeWidget>

#include <QAction>
#include <QComboBox>
#include <QDockWidget>
#include <QListWidget>
#include <QProcess>
#include <QScopeGuard>
#include <QLabel>
#include <QLineEdit>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTemporaryDir>
#include <QtTest>

class TestWorkspace : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(branding);
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void cleanupTestCase() {
        // 最後兩個工作區視窗會把取消的 Git 查詢交給應用程式回收。
        // The last two workspace windows hand their cancelled Git queries to the application.
        QTRY_VERIFY(qApp->findChildren<QProcess*>(Qt::FindDirectChildrenOnly).isEmpty());
    }

    void changingProjectDiscardsSearchResults() {
        QTemporaryDir oldProject;
        QTemporaryDir currentProject;
        QFile file(oldProject.filePath("old.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("needle");
        file.close();
        je::FileIndex index;
        je::SearchPanel panel(&index);
        index.rebuild(oldProject.path());
        QTRY_VERIFY(index.isReady());
        panel.focusSearch("needle");
        for (auto* field : panel.findChildren<QLineEdit*>()) {
            if (field->text() == "needle") {
                emit field->returnPressed();
            }
        }
        auto* results = panel.findChild<QTreeWidget*>();
        QVERIFY(results);
        QTRY_COMPARE(results->topLevelItemCount(), 1);
        index.rebuild(currentProject.path());
        QTRY_VERIFY(index.isReady());
        QCOMPARE(results->topLevelItemCount(), 0);
    }

    void convertPythonModuleAndPackageSafely() {
        QTemporaryDir project;
        QVERIFY(project.isValid());
        const QString module = project.filePath("tools.py");
        const QString folder = project.filePath("tools");
        const QString init = project.filePath("tools/__init__.py");
        const QByteArray bytes = "value = 1\r\n";
        QFile file(module);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        je::CodeEditor editor;
        je::RefactorIntegration::Hooks hooks;
        hooks.editorForPath = [&](const QString& path) { return path == editor.filePath() ? &editor : nullptr; };
        hooks.pathRenamed = [&](const QString& oldPath, const QString& newPath) {
            QCOMPARE(editor.filePath(), oldPath);
            editor.setFilePath(newPath);
        };
        je::RefactorIntegration refactor(nullptr, hooks);
        editor.setFilePath(module);
        editor.document()->setModified(true);
        refactor.onProjectTreeRequest("to_package", module);
        QVERIFY(!QFile::exists(folder));
        editor.document()->setModified(false);
        QVERIFY(QDir().mkdir(folder));
        refactor.onProjectTreeRequest("to_package", module);
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
        QVERIFY(file.exists());
        QVERIFY(QDir().rmdir(folder));
        refactor.onProjectTreeRequest("to_package", module);
        QVERIFY(!je::BackgroundTasks::instance().active().isEmpty());
        QTRY_COMPARE(editor.filePath(), init);
        QVERIFY(!file.exists());
        QFile extra(project.filePath("tools/.hidden"));
        QVERIFY(extra.open(QIODevice::WriteOnly));
        extra.close();
        refactor.onProjectTreeRequest("to_module", folder);
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
        QVERIFY(!file.exists());
        QVERIFY(extra.remove());
        refactor.onProjectTreeRequest("to_module", folder);
        QTRY_COMPARE(editor.filePath(), module);
        QVERIFY(!QFile::exists(folder));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
        file.close();
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("from . import sibling\n");
        file.close();
        refactor.onProjectTreeRequest("to_package", module);
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
        QVERIFY(file.exists());
        QVERIFY(!QFile::exists(folder));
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

    void missingProjectsAreGreyedOutWithoutBlocking() {
        const QString present = config_.filePath("present");
        const QString gone = config_.filePath("gone");
        QVERIFY(QDir().mkpath(present));
        const QVariant previous = je::openSettings()->value(je::settings_keys::kRecentProjects);
        const auto restore = qScopeGuard([previous] { je::openSettings()->setValue(je::settings_keys::kRecentProjects, previous); });
        je::openSettings()->setValue(je::settings_keys::kRecentProjects, QStringList{gone, present});
        je::WelcomePage page;
        page.refresh();
        auto* list = page.findChild<QListWidget*>();
        QVERIFY(list);
        // 先全部列出，再由工作執行緒把找不到的變灰 / Everything is listed first; a worker greys out the missing one.
        QCOMPARE(list->count(), 2);
        QTRY_VERIFY(!list->item(0)->flags().testFlag(Qt::ItemIsEnabled));
        QVERIFY(list->item(1)->flags().testFlag(Qt::ItemIsEnabled));
        QCOMPARE(list->currentItem(), list->item(1));
        QSignalSpy opened(&page, &je::WelcomePage::openProjectRequested);
        emit list->itemActivated(list->item(0));
        auto* search = page.findChild<QLineEdit*>();
        search->setText("gone");
        QTest::keyClick(search, Qt::Key_Return);
        QVERIFY(opened.isEmpty());
    }

    void servicesShowAndLaunchTheSelectedConfiguration() {
        je::RunPanel run;
        je::TestsPanel tests;
        je::ServicesPanel services(&run, &tests, nullptr);
        auto* list = services.findChild<QTreeWidget*>();
        QVERIFY(list);
        je::RunConfig first;
        first.name = "App";
        first.target = "main.py";
        je::RunConfig second;
        second.name = "Docs";
        second.kind = je::RunConfig::Kind::Sphinx;
        second.target = "docs";
        services.setConfigs({first, second});
        QCOMPARE(list->topLevelItemCount(), 2);
        list->setCurrentItem(list->topLevelItem(1));
        services.setConfigs({second, first});
        QVERIFY(list->currentItem());
        QCOMPARE(list->currentItem()->text(2), second.target);
        QString chosen;
        connect(&services, &je::ServicesPanel::runRequested, this, [&](const je::RunConfig& config) { chosen = config.name; });
        emit list->itemActivated(list->currentItem(), 0);
        QCOMPARE(chosen, second.name);
        services.setConfigs({});
        QCOMPARE(list->topLevelItemCount(), 0);
    }

    void automaticRunImportDoesNotBlockOrRetargetAnotherProject() {
        QTemporaryDir first;
        QTemporaryDir second;
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        auto writeConfig = [](const QTemporaryDir& project, const QByteArray& name) {
            QVERIFY(QDir(project.path()).mkpath(".idea"));
            QFile file(project.filePath(".idea/workspace.xml"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("<project><component name=\"RunManager\"><configuration name=\"" + name
                + "\" type=\"PythonConfigurationType\"><option name=\"SCRIPT_NAME\" value=\"main.py\"/>"
                  "</configuration></component></project>");
        };
        writeConfig(first, "oldConfig");
        writeConfig(second, "newConfig");
        je::MainWindow window;
        window.startWith(first.path());
        auto has = [&window](const QString& name) {
            for (auto* box : window.findChildren<QComboBox*>()) {
                if (box->findData(name) >= 0) {
                    return true;
                }
            }
            return false;
        };
        QVERIFY(!has("oldConfig"));
        window.startWith(second.path());
        QVERIFY(!has("newConfig"));
        QTRY_VERIFY(has("newConfig"));
        QVERIFY(!has("oldConfig"));
        window.startWith(first.path());
        QTRY_VERIFY(has("oldConfig"));
        QVERIFY(!has("newConfig"));
    }

    void memoryIndicatorDescribesWhatItCounts() {
        QTemporaryDir project;
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        je::MainWindow window;
        window.startWith(project.path());
        window.show();
        auto* label = window.findChild<QLabel*>("MemoryIndicator");
        QVERIFY(label);
#ifdef Q_OS_WIN
        QTRY_VERIFY(label->toolTip().contains("Child processes"));
        QVERIFY(label->toolTip().contains("Editor"));
        QVERIFY(label->text().endsWith(" MB"));
#else
        QTRY_VERIFY(label->toolTip().contains("Editor"));
#endif
    }

    void firstRunToolWindowsLeaveRoomForCode() {
        QTemporaryDir dir;
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        je::MainWindow window;
        window.startWith(dir.path());
        window.resize(1152, 720);
        window.show();
        auto* side = window.findChild<QDockWidget*>("ProjectDock");
        auto* commit = window.findChild<QDockWidget*>("CommitDock");
        QVERIFY(side && commit);
        QTRY_VERIFY(side->isVisible());
        auto* dock = window.findChild<QDockWidget*>("RunDock");
        QVERIFY(dock);
        dock->show();
        QCoreApplication::processEvents();
        QCOMPARE_LE(window.width(), 1152);
        QVERIFY2(side->width() < window.width() * 0.28,
                 qPrintable(QString("Project %1px, Commit minimum %2px, window %3px")
                                .arg(side->width()).arg(commit->minimumSizeHint().width()).arg(window.width())));
    }

    void moveAndReturnLiveToolTabsWithoutRecreatingThem() {
        QTemporaryDir project;
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        je::MainWindow window;
        window.startWith(project.path());
        window.show();
        auto byShortcut = [&window](const QString& keys) -> QAction* {
            for (auto* action : window.findChildren<QAction*>()) {
                if (action->shortcuts().contains(QKeySequence(keys))) {
                    return action;
                }
            }
            return nullptr;
        };
        auto* toggle = byShortcut("Alt+Shift+Return");
        auto* services = byShortcut("Alt+8");
        auto* quick = byShortcut("Ctrl+Alt+Return");
        auto* maximize = byShortcut("Ctrl+Shift+'");
        QVERIFY(toggle && services && quick && maximize);
        auto* tabs = window.findChild<QTabWidget*>("EditorTabs");
        QVERIFY(tabs);
        QVERIFY(!window.findChild<je::ServicesPanel*>());
        services->trigger();
        auto* dock = window.findChild<QDockWidget*>("ServicesDock");
        QVERIFY(dock && dock->isVisible());
        QPointer<QWidget> original = window.findChild<je::ServicesPanel*>();
        QVERIFY(original && dock->widget() == original);
        QCOMPARE(tabs->count(), 0);
        maximize->trigger();
        toggle->trigger();
        QCOMPARE(tabs->currentWidget(), original.data());
        maximize->trigger();
        QCoreApplication::processEvents();
        QVERIFY(!dock->widget());
        QVERIFY(!dock->toggleViewAction()->isEnabled());
        QVERIFY(!dock->isVisible());
        services->trigger();
        QCOMPARE(window.findChildren<je::ServicesPanel*>().size(), 1);
        QCOMPARE(tabs->currentWidget(), original.data());
        QVERIFY(!dock->isVisible());
        quick->trigger();
        auto* popup = window.findChild<je::QuickOpenDialog*>();
        QVERIFY(popup);
        auto* choices = popup->findChild<QListWidget*>();
        QTRY_VERIFY(choices->count() >= 2);
        popup->reject();
        emit tabs->tabCloseRequested(tabs->currentIndex());
        QVERIFY(original);
        QVERIFY(dock->toggleViewAction()->isEnabled());
        QCOMPARE(dock->widget(), original.data());
        QVERIFY(dock->isVisible());
        QCOMPARE(tabs->count(), 0);
        toggle->trigger();
        QCOMPARE(tabs->currentWidget(), original.data());
        toggle->trigger();
        QCOMPARE(dock->widget(), original.data());
    }

    void editorKeepsNewLineShortcutWhenToolsHaveQuickActions() {
        QTemporaryDir project;
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        const QString filename = project.filePath("file.txt");
        QFile file(filename);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("example");
        file.close();
        je::MainWindow window;
        window.startWith(filename);
        window.show();
        auto* editor = window.findChild<je::CodeEditor*>();
        QVERIFY(editor);
        editor->setFocus();
        QTRY_VERIFY(editor->hasFocus());
        QTest::keyClick(editor, Qt::Key_Return, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(editor->toPlainText(), QString("\nexample"));
        QVERIFY(!window.findChild<je::QuickOpenDialog*>());
    }

    void scratchNamesAndListingsAreBounded() {
        QTemporaryDir dir;
        std::atomic_bool cancel = false;
        for (const auto& suffix : {"../escape", "a/abs", "b\\c", "a..b", "name:stream", ""}) {
            QVERIFY(je::createScratch(dir.path(), suffix, cancel).path.isEmpty());
        }
        for (int i = 0; i < 4; ++i) {
            const auto result = je::createScratch(dir.path(), "test.py", cancel);
            QVERIFY2(!result.path.isEmpty(), qPrintable(result.error));
            QFile file(result.path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addDays(i - 4), QFileDevice::FileModificationTime));
        }
        auto listing = je::recentScratches(dir.path(), cancel, 2);
        QVERIFY(listing.truncated);
        QCOMPARE(listing.files.size(), 2);
        QCOMPARE(listing.files.at(0).name, "scratch_4.test.py");
        QCOMPARE(listing.files.at(1).name, "scratch_3.test.py");
        cancel = true;
        QVERIFY(je::createScratch(dir.path(), "py", cancel).path.isEmpty());
        QVERIFY(je::recentScratches(dir.path(), cancel).files.isEmpty());
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 4);
    }

    void scratchCommandsReturnBeforeDiskWorkAndKeepBothCreations() {
        QTemporaryDir project;
        const auto reset = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
        je::MainWindow window;
        window.startWith(project.path());
        window.show();
        const QDir folder(config_.filePath("scratches"));
        QVERIFY(QDir().mkpath(folder.path()));
        QFile existing(folder.filePath("scratch_1.txt"));
        QVERIFY(existing.open(QIODevice::WriteOnly));
        existing.write("keep");
        existing.close();
        auto command = [&window](const QString& title) -> QAction* {
            for (auto* action : window.findChildren<QAction*>()) {
                if (action->text() == title) {
                    return action;
                }
            }
            return nullptr;
        };
        auto* create = command("New Scratch File…");
        auto* list = command("Scratch Files…");
        QVERIFY(create && list);
        create->trigger();
        auto* select = window.findChild<je::QuickOpenDialog*>();
        QVERIFY(select);
        emit select->chosen("txt");
        emit select->chosen("txt");
        select->reject();
        QVERIFY(window.findChildren<je::CodeEditor*>().isEmpty());
        QTRY_COMPARE(window.findChildren<je::CodeEditor*>().size(), 2);
        QVERIFY(existing.open(QIODevice::ReadOnly));
        QCOMPARE(existing.readAll(), QByteArray("keep"));
        QVERIFY(folder.exists("scratch_2.txt"));
        QVERIFY(folder.exists("scratch_3.txt"));
        list->trigger();
        auto* dialog = window.findChild<je::QuickOpenDialog*>();
        QVERIFY(dialog);
        auto* results = dialog->findChild<QListWidget*>();
        QVERIFY(results);
        QCOMPARE(results->count(), 0);
        QTRY_COMPARE(results->count(), 3);
        dialog->reject();
    }

    void workspaceFollowsTabsAndRestoresPanels() {
        const QString original = QDir::currentPath();
        QTemporaryDir project;
        QVERIFY(project.isValid());
        je::MainWindow window;
        window.startWith(project.path());
        window.show();
        auto* panel = window.findChild<QDockWidget*>("RunDock");
        auto* shortcuts = window.findChild<QWidget*>("WorkspaceShortcuts");
        QVERIFY(panel && shortcuts);
        auto* rail = window.findChild<QToolBar*>("ActivityBar");
        QVERIFY(rail && rail->isVisible());
        const auto buttons = rail->findChildren<QToolButton*>();
        QVERIFY(buttons.size() > 5);
        for (const QToolButton* button : buttons) {
            if (button->objectName().startsWith("tool.")) {
                const QImage image = button->icon().pixmap(24).toImage();
                QVERIFY(!image.isNull());
                QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
                QTRY_VERIFY(!button->toolTip().isEmpty() && !button->accessibleName().isEmpty());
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
        QVERIFY(restored.findChild<QDockWidget*>("RunDock")->isVisible());
        QVERIFY(QDir::setCurrent(original));
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestWorkspace)
#include "test_workspace.moc"
