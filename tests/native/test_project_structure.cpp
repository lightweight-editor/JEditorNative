#include "core/BackgroundTasks.h"
#include "core/BreakpointStore.h"
#include "core/FileIndex.h"
#include "core/Settings.h"
#include "core/LspClient.h"
#include "ui/CodeEditor.h"
#include "ui/LspManager.h"
#include "ui/MainWindow.h"
#include "ui/NotificationCenter.h"
#include "ui/ProjectStructurePage.h"
#include "ui/ProjectView.h"
#include "ui/QuickOpenDialog.h"
#include "ui/SearchPanel.h"
#include "ui/SettingsDialog.h"
#include "ui/TerminalPanel.h"
#include "ui/TodoPanel.h"

#include "RestoreWorkingDirectory.h"

#include <QAction>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QFileSystemModel>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabBar>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

namespace {

QAction* actionFor(QWidget& window, const QKeySequence& sequence) {
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->shortcuts().contains(sequence)) {
            return action;
        }
    }
    return nullptr;
}

QAction* menuAction(QMenu* menu, const QString& text) {
    for (auto* action : menu->actions()) {
        if (action->text() == text) {
            return action;
        }
    }
    return nullptr;
}

QStringList hitPaths(QSignalSpy& finished) {
    QStringList paths;
    if (finished.isEmpty() && !finished.wait(5000)) {
        return {};
    }
    const auto hits = finished.takeFirst().first().value<QList<je::SearchHit>>();
    for (const auto& hit : hits) {
        paths.append(hit.path);
    }
    return paths;
}

QLineEdit* fieldWithPlaceholder(QWidget& panel, const QString& text) {
    for (auto* field : panel.findChildren<QLineEdit*>()) {
        if (field->placeholderText() == text) {
            return field;
        }
    }
    return nullptr;
}

void submitNewFile(je::ProjectView* tree, const QString& requested, const QString& nextRoot) {
    const auto pos = tree->viewport()->rect().bottomRight() - QPoint(5, 5);
    QVERIFY(!tree->indexAt(pos).isValid());
    bool submitted = false;
    QTimer::singleShot(0, tree, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QVERIFY(menu);
        const auto close = qScopeGuard([menu] { menu->close(); });
        auto* create = menuAction(menu, "New");
        QVERIFY(create && create->menu());
        auto* file = menuAction(create->menu(), "File…");
        QVERIFY(file);
        QTimer::singleShot(0, tree, [&] {
            auto* name = tree->findChild<QInputDialog*>();
            QVERIFY(name);
            name->setTextValue(requested);
            submitted = true;
            name->accept();
        });
        file->trigger();
        QVERIFY(!je::BackgroundTasks::instance().active().isEmpty());
        if (!nextRoot.isEmpty()) {
            tree->setProject(je::ProjectLayout(nextRoot));
        }
    });
    QContextMenuEvent event(QContextMenuEvent::Mouse, pos, tree->viewport()->mapToGlobal(pos));
    QApplication::sendEvent(tree->viewport(), &event);
    QVERIFY(submitted);
}

}  // namespace

class TestProjectStructure : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        Q_INIT_RESOURCE(branding);
        QVERIFY(config_.isValid());
        QVERIFY(files_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        for (const auto& path : {"app/notes.txt", "app/test/test_case.py", "library/pkg/tool.py", "library/out/skip.py",
                                 "unrelated/secret.py"}) {
            QFile file(files_.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("# TODO needle\n");
        }
    }

    void init() {
        project_ = je::ProjectLayout(files_.filePath("app"));
        QVERIFY(project_.mark("test", je::FolderRole::Tests));
        QVERIFY(project_.mark(files_.filePath("library"), je::FolderRole::Content));
        QVERIFY(project_.mark(files_.filePath("library/pkg"), je::FolderRole::Sources));
        QVERIFY(project_.mark(files_.filePath("library/out"), je::FolderRole::Excluded));
        project_.save();
    }

    void cleanup() {
        QVERIFY(QDir::setCurrent(original_));
        QTRY_VERIFY(QCoreApplication::instance()->findChildren<QProcess*>(QString(), Qt::FindDirectChildrenOnly).isEmpty());
    }

    void persistedContentRootsDriveTheIndex() {
        const QDir dir(files_.filePath("persisted"));
        const QString project = dir.filePath("app");
        for (const auto& path : {"app/main.txt", "library/tool.txt", "library/data/ignored.txt", "other/secret.txt"}) {
            QFile file(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        QJsonArray folders;
        folders.append(QJsonObject{{"role", "content"}, {"path", dir.filePath("library")}});
        auto settings = je::openSettings();
        settings->setValue(je::projectKey(project, "folders"), QJsonDocument(folders).toJson(QJsonDocument::Compact));
        settings->setValue(je::projectKey(project, "excluded"), QStringList{"../library/data"});
        settings->sync();
        je::MainWindow window;
        window.openProject(project);
        auto* index = window.findChild<je::FileIndex*>();
        QVERIFY(index);
        QTRY_VERIFY(index->isReady());
        QCOMPARE(index->files(), (QStringList{"../library/tool.txt", "main.txt"}));
    }

    // Git 忽略的大資料夾會問要不要排除，答應之後就不再索引 / A large folder that Git ignores: it asks whether to exclude it, and once told to it is no longer indexed.
    void aLargeIgnoredFolderIsOfferedForExclusion() {
        constexpr int kMany = 5000;
        const QDir dir(files_.filePath("large"));
        QVERIFY(dir.mkpath("assets/raw") && dir.mkpath("src"));
        for (int i = 0; i < kMany; ++i) {
            QFile file(dir.filePath(QStringLiteral("assets/raw/%1.bin").arg(i)));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        QFile code(dir.filePath("src/app.py"));
        QFile ignore(dir.filePath(".gitignore"));
        QVERIFY(code.open(QIODevice::WriteOnly) && ignore.open(QIODevice::WriteOnly) && ignore.write("/assets/\n") > 0);
        ignore.close();
        QProcess git;
        git.setWorkingDirectory(dir.path());
        git.start("git", {"init", "-q"});
        if (!git.waitForFinished() || git.exitCode() != 0) {
            QSKIP("git is not available");
        }
        const auto advice = [](const je::MainWindow& window) {
            QList<je::NotificationEntry> found = window.findChild<je::NotificationCenter*>()->log().entries();
            found.removeIf([](const je::NotificationEntry& entry) { return entry.group != u"Project Folders"; });
            return found;
        };
        je::MainWindow window;
        window.openProject(dir.path());
        auto* index = window.findChild<je::FileIndex*>();
        QTRY_VERIFY(index->isReady());
        QCOMPARE(index->files().size(), kMany + 2);
        QTRY_COMPARE_WITH_TIMEOUT(advice(window).size(), 1, 20000);
        const auto entry = advice(window).first();
        QVERIFY(entry.content.contains("assets (") && !entry.content.contains("assets/raw"));
        QCOMPARE(entry.actions.size(), 2);
        window.findChild<je::NotificationCenter*>()->runAction(entry.id, 0);
        QTRY_VERIFY(index->isReady() && index->files().size() == 2);
        QCOMPARE(je::ProjectLayout::load(dir.path()).excluded(), QStringList{"assets"});
    }

    void shortcutShowsProjectStructureAndCancelKeepsThePreviousSettings() {
        je::MainWindow window;
        window.openProject(project_.root());
        auto* index = window.findChild<je::FileIndex*>();
        auto* action = actionFor(window, QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_S));
        QVERIFY(index && action);
        QTRY_VERIFY(index->isReady());
        for (bool apply : {false, true}) {
            bool changed = false;
            QTimer::singleShot(0, &window, [&] {
                auto* dialog = window.findChild<je::SettingsDialog*>();
                QVERIFY(dialog);
                const auto close = qScopeGuard([dialog] { dialog->reject(); });
                auto* page = dialog->findChild<je::ProjectStructurePage*>();
                QVERIFY(page && page->isVisible());
                auto* tree = page->findChild<QTreeWidget*>();
                QVERIFY(tree);
                QCOMPARE(tree->topLevelItemCount(), 5);
                auto* box = qobject_cast<QComboBox*>(tree->itemWidget(tree->topLevelItem(1), 1));
                QVERIFY(box);
                box->setCurrentText("Sources Root");
                auto* buttons = dialog->findChild<QDialogButtonBox*>(QString(), Qt::FindDirectChildrenOnly);
                QVERIFY(buttons);
                if (apply) {
                    buttons->button(QDialogButtonBox::Apply)->click();
                }
                changed = true;
            });
            action->trigger();
            QVERIFY(changed);
            QTRY_VERIFY(index->isReady());
            const auto saved = je::ProjectLayout::load(project_.root());
            QCOMPARE(saved.roleAt("test"), std::optional{apply ? je::FolderRole::Sources : je::FolderRole::Tests});
            QCOMPARE(index->files(je::ProjectScope::Tests).isEmpty(), apply);
        }
    }

    void closingTheProjectResetsItsState() {
        const RestoreWorkingDirectory restore;
        const bool homeAccessible = QDir::setCurrent(QDir::homePath());
        QVERIFY(QDir::setCurrent(original_));
        const auto expected = homeAccessible ? QDir::homePath() : QCoreApplication::applicationDirPath();
        je::MainWindow window;
        window.openProject(project_.root());
        // getcwd 傳回解析過連結的路徑（macOS 的 /var 是 /private/var）/ getcwd resolves links (macOS's /var is /private/var).
        QCOMPARE(QFileInfo(QDir::currentPath()).canonicalFilePath(), QFileInfo(project_.root()).canonicalFilePath());
        auto* index = window.findChild<je::FileIndex*>();
        auto* breakpoints = window.findChild<je::BreakpointStore*>();
        auto* terminals = window.findChild<je::TerminalPanel*>();
        QVERIFY(index && breakpoints && terminals);
        QTRY_VERIFY(index->isReady());
        const QString file = files_.filePath("app/notes.txt");
        QVERIFY(window.openFile(file));
        breakpoints->toggle(file, 0);
        terminals->newTerminal();
        QVERIFY(terminals->currentTerminal());
        QAction* close = nullptr;
        for (auto* action : window.findChildren<QAction*>()) {
            if (action->text() == "Close Project") {
                close = action;
            }
        }
        QVERIFY(close);
        close->trigger();
        // 目前目錄、終端機、中斷點與索引都不再指向關掉的專案 / The current directory, terminals, breakpoints and
        // the index no longer point at the closed project.
        QCOMPARE(QFileInfo(QDir::currentPath()).canonicalFilePath(), QFileInfo(expected).canonicalFilePath());
        QVERIFY(QFileInfo(QDir::currentPath()) != QFileInfo(project_.root()));
        QVERIFY(!terminals->currentTerminal());
        QVERIFY(breakpoints->paths().isEmpty());
        QVERIFY(index->root().isEmpty());
        // 中斷點跟著專案存起來，重新開啟就回來 / The breakpoint was saved with the project and returns with it.
        window.openProject(project_.root());
        QCOMPARE(breakpoints->paths().size(), 1);
    }

    void rootPickerDistinguishesFoldersWithTheSameName() {
        const auto other = files_.filePath("outside/app");
        QVERIFY(QDir().mkpath(other));
        QVERIFY(project_.mark(other, je::FolderRole::Content));
        auto* tree = new je::ProjectView;
        std::unique_ptr<QWidget> panel(tree->createPanel());
        tree->setProject(project_);
        auto* roots = panel->findChild<QComboBox*>("ProjectRoots");
        QVERIFY(roots);
        QCOMPARE(roots->count(), 3);
        QVERIFY(roots->itemText(0) != roots->itemText(2));
        QCOMPARE(roots->itemText(1), QString("library"));
        QCOMPARE(roots->itemData(2).toString(), other);
    }

    void rootPickerSelectsOnlyAttachedFoldersAndProtectsExternalFiles() {
        je::MainWindow window;
        window.openProject(project_.root());
        window.resize(1160, 760);
        window.show();
        auto* tree = window.findChild<je::ProjectView*>();
        auto* roots = window.findChild<QComboBox*>("ProjectRoots");
        QVERIFY(tree && roots);
        QTRY_VERIFY(tree->isVisible());
        QCOMPARE(roots->count(), 2);
        auto* model = qobject_cast<QFileSystemModel*>(tree->model());
        QVERIFY(model);
        // 拖出去只給路徑，不能把檔案搬走 / Dragging out gives the path and can never move the file.
        QVERIFY(tree->dragEnabled() && !tree->acceptDrops());
        QCOMPARE(model->supportedDragActions(), Qt::DropActions(Qt::CopyAction));
        const auto attached = files_.filePath("library/pkg");
        tree->selectPath(attached);
        QTRY_COMPARE(model->filePath(tree->currentIndex()), attached);
        QCOMPARE(roots->currentData().toString(), files_.filePath("library"));
        tree->selectPath(files_.filePath("unrelated/secret.py"));
        QCOMPARE(model->filePath(tree->currentIndex()), attached);
        QTRY_VERIFY(!tree->visualRect(tree->currentIndex()).isEmpty());
        const auto pos = tree->visualRect(tree->currentIndex()).center();
        bool marked = false;
        QTimer::singleShot(0, tree, [&] {
            auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            QVERIFY(popup);
            const auto close = qScopeGuard([popup] { popup->close(); });
            QVERIFY(!menuAction(popup, "Delete…"));
            QVERIFY(!menuAction(popup, "Rename…"));
            QVERIFY(!menuAction(popup, "New"));
            auto* mark = menuAction(popup, "Mark Directory as");
            QVERIFY(mark && mark->menu());
            auto* tests = menuAction(mark->menu(), "Test Sources Root");
            QVERIFY(tests);
            tests->trigger();
            marked = true;
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, pos, tree->viewport()->mapToGlobal(pos));
        QApplication::sendEvent(tree->viewport(), &event);
        QVERIFY(marked);
        QCOMPARE(je::ProjectLayout::load(project_.root()).roleAt(attached), std::optional{je::FolderRole::Tests});
        QCOMPARE(roots->currentData().toString(), files_.filePath("library"));
        const auto primaryFile = files_.filePath("app/notes.txt");
        tree->selectPath(primaryFile);
        QCOMPARE(roots->currentData().toString(), files_.filePath("app"));
        QCOMPARE(model->filePath(tree->currentIndex()), primaryFile);
        roots->setCurrentIndex(1);
        QVERIFY(!tree->currentIndex().isValid() || model->filePath(tree->currentIndex()) != primaryFile);
    }

    void findInFilesSupportsSourcesTestsAndAbsoluteFolders() {
        je::FileIndex index;
        index.setLayout(project_);
        QTRY_VERIFY(index.isReady());
        je::SearchPanel search(&index);
        auto* scope = search.findChild<QComboBox*>(QString(), Qt::FindDirectChildrenOnly);
        auto* worker = search.findChild<je::ProjectSearch*>();
        auto* input = fieldWithPlaceholder(search, "Find in files");
        auto* directory = fieldWithPlaceholder(search, "Folder or relative path");
        QVERIFY(scope && worker && input && directory);
        QSignalSpy finished(worker, &je::ProjectSearch::finished);
        search.focusReplace("needle");
        emit input->returnPressed();
        QCOMPARE(hitPaths(finished), (QStringList{"../library/pkg/tool.py", "notes.txt", "test/test_case.py"}));
        scope->setCurrentText("Tests");
        emit input->returnPressed();
        QCOMPARE(hitPaths(finished), QStringList{"test/test_case.py"});
        scope->setCurrentText("Directory");
        directory->setText(project_.root());
        emit input->returnPressed();
        QCOMPARE(hitPaths(finished), (QStringList{"notes.txt", "test/test_case.py"}));
        directory->setText(files_.filePath("library"));
        emit input->returnPressed();
        QCOMPARE(hitPaths(finished), QStringList{"../library/pkg/tool.py"});
        scope->setCurrentText("Sources");
        emit input->returnPressed();
        QCOMPARE(hitPaths(finished), QStringList{"../library/pkg/tool.py"});
        for (auto* button : search.findChildren<QToolButton*>()) {
            if (button->text() == "Replace All") {
                button->click();
                break;
            }
        }
        auto* box = search.findChild<QMessageBox*>();
        QVERIFY(box);
        QVERIFY(box->informativeText().contains("outside the main project folder"));
        box->button(QMessageBox::No)->click();
    }

    void todoAndGoToFileUseTheSameScopeSnapshots() {
        je::MainWindow window;
        window.openProject(project_.root());
        auto* index = window.findChild<je::FileIndex*>();
        auto* todo = window.findChild<je::TodoPanel*>();
        QVERIFY(index && todo);
        QTRY_VERIFY(index->isReady());
        auto* scope = todo->findChild<QComboBox*>(QString(), Qt::FindDirectChildrenOnly);
        auto* worker = todo->findChild<je::ProjectSearch*>();
        QVERIFY(scope && worker);
        QSignalSpy finished(worker, &je::ProjectSearch::finished);
        scope->setCurrentText("Tests");
        QCOMPARE(hitPaths(finished), QStringList{"test/test_case.py"});
        scope->setCurrentText("Sources");
        QCOMPARE(hitPaths(finished), QStringList{"../library/pkg/tool.py"});

        auto* action = actionFor(window, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
        QVERIFY(action);
        action->trigger();
        auto* popup = window.findChild<je::QuickOpenDialog*>();
        QVERIFY(popup);
        auto* tabs = popup->findChild<QTabBar*>();
        auto* list = popup->findChild<QListWidget*>();
        QVERIFY(tabs && list);
        QCOMPARE(tabs->count(), 3);
        QTRY_COMPARE(list->count(), 3);
        tabs->setCurrentIndex(1);
        QTRY_COMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QString("tool.py"));
        tabs->setCurrentIndex(2);
        QTRY_COMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QString("test_case.py"));
        popup->reject();
    }

    void projectMenuCannotCreateFilesOutsideTheSelectedRoot_data() {
        QTest::addColumn<QString>("requested");
        QTest::addColumn<bool>("safe");
        QTest::addColumn<bool>("switchProject");
        QTest::newRow("escape") << QString("../outside.txt") << false << false;
        QTest::newRow("nested") << QString("new/nested.txt") << true << false;
        QTest::newRow("switch") << QString("new/previous.txt") << true << true;
    }

    void projectMenuCannotCreateFilesOutsideTheSelectedRoot() {
        QFETCH(QString, requested);
        QFETCH(bool, safe);
        QFETCH(bool, switchProject);
        auto* tree = new je::ProjectView;
        std::unique_ptr<QWidget> panel(tree->createPanel());
        panel->resize(480, 500);
        panel->show();
        tree->setProject(project_);
        QTRY_VERIFY(tree->isVisible());
        QSignalSpy messages(tree, &je::ProjectView::message);
        QSignalSpy opened(tree, &je::ProjectView::fileActivated);
        QSignalSpy refresh(tree, &je::ProjectView::reindexRequested);
        submitNewFile(tree, requested, switchProject ? files_.filePath("library") : QString());
        if (switchProject) {
            QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
            QVERIFY(opened.isEmpty() && messages.isEmpty() && refresh.isEmpty());
            return;
        }
        QTRY_VERIFY(!messages.isEmpty() || !opened.isEmpty());
        QVERIFY(!QFileInfo::exists(files_.filePath("outside.txt")));
        if (safe) {
            QCOMPARE(opened.size(), 1);
            QCOMPARE(refresh.size(), 1);
            const auto created = QDir(project_.root()).filePath(requested);
            QCOMPARE(opened.first().first().toString(), created);
            QVERIFY(QFileInfo::exists(created));
        } else {
            QVERIFY(opened.isEmpty());
            QVERIFY(refresh.isEmpty());
        }
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

    void changingLayoutReinitializesUnsupportedServersWithOpenDocuments() {
        auto settings = je::openSettings();
        settings->setValue("lsp/json", QStringLiteral("\"") + QString::fromUtf8(JEDITOR_TEST_DOCS) + u'"');
        settings->sync();
        const auto path = files_.filePath("app/unsaved.json");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{}");
        file.close();
        je::MainWindow window;
        window.openProject(project_.root());
        auto* editor = window.openFile(path);
        auto* tree = window.findChild<je::ProjectView*>();
        auto* manager = window.findChild<je::LspManager*>();
        QVERIFY(editor && tree && manager);
        auto* first = manager->clientFor("json");
        QVERIFY(first);
        QTRY_VERIFY(first->isReady());
        const auto folders = [](je::LspClient* client) {
            QSignalSpy sent(client, &je::LspClient::messageSent);
            client->processMessage({{"jsonrpc", "2.0"}, {"id", 23}, {"method", "workspace/workspaceFolders"}});
            QStringList result;
            const auto reply = sent.last().first().toJsonObject().value("result").toArray();
            for (const auto& folder : reply) {
                result.append(je::uriToPath(folder.toObject().value("uri").toString()));
            }
            return result;
        };
        QCOMPARE(folders(first), (QStringList{project_.root(), files_.filePath("app/test"), files_.filePath("library"),
                                             files_.filePath("library/pkg")}));
        QTRY_COMPARE(editor->currentText(), QString("{}"));
        editor->insertPlainText("{");
        QTRY_VERIFY(!manager->diagnostics(path).isEmpty());
        int started = 0;
        connect(manager, &je::LspManager::clientStarted, this, [&started] { ++started; });
        QVERIFY(project_.remove(files_.filePath("library")));
        emit tree->layoutEdited(project_);
        QTRY_COMPARE(started, 1);
        auto* next = manager->clientFor("json");
        QVERIFY(next && next != first);
        QSignalSpy diagnostics(next, &je::LspClient::diagnosticsPublished);
        QTRY_VERIFY(next->isReady());
        QCOMPARE(folders(next), (QStringList{project_.root(), files_.filePath("app/test")}));
        QTRY_VERIFY(!diagnostics.isEmpty());
        QTRY_VERIFY(!manager->diagnostics(path).isEmpty());
        QVERIFY(editor->document()->isModified());
    }

    void aNewInterpreterRestartsThePythonServer() {
        auto settings = je::openSettings();
        settings->setValue("lsp/python", QStringLiteral("\"") + QString::fromUtf8(JEDITOR_TEST_DOCS) + u'"');
        settings->sync();
        const auto environment = [this](const QString& name) {
            const QDir root(files_.filePath(name));
            QFile config(root.filePath("pyvenv.cfg"));
            QFile python(root.filePath("bin/python"));
            return root.mkpath("bin") && config.open(QIODevice::WriteOnly) && python.open(QIODevice::WriteOnly) ? python.fileName()
                                                                                                               : QString();
        };
        const auto told = [](je::LspClient* client) {
            QSignalSpy sent(client, &je::LspClient::messageSent);
            const QJsonArray items{QJsonObject{{"section", "python"}}, QJsonObject{{"section", "unknown"}}};
            client->processMessage({{"jsonrpc", "2.0"}, {"id", 31}, {"method", "workspace/configuration"},
                                    {"params", QJsonObject{{"items", items}}}});
            return sent.last().first().toJsonObject().value("result").toArray();
        };
        QString chosen = environment("env-a");
        je::LspManager manager;
        manager.setPythonInterpreterSource([&chosen] { return chosen; });
        manager.setProjectRoot(files_.path());
        auto* first = manager.clientFor("python");
        QVERIFY(first);
        QCOMPARE(told(first), (QJsonArray{QJsonObject{{"pythonPath", chosen}}, QJsonValue::Null}));
        manager.refreshPythonInterpreter();
        QCOMPARE(manager.clientFor("python"), first);
        chosen = environment("env-b");
        qRegisterMetaType<je::LspClient*>();
        QSignalSpy started(&manager, &je::LspManager::clientStarted);
        manager.refreshPythonInterpreter();
        QCOMPARE(started.size(), 1);
        QCOMPARE(told(manager.clientFor("python")).first().toObject().value("pythonPath").toString(), chosen);
        // 不是環境的路徑不傳，免得伺服器回報錯誤 / A path without an environment is not passed on, or the server would report an error.
        chosen = files_.filePath("nowhere/python");
        manager.refreshPythonInterpreter();
        QCOMPARE(told(manager.clientFor("python")), (QJsonArray{QJsonValue::Null, QJsonValue::Null}));
        settings->remove("lsp/python");
    }

private:
    QString original_ = QDir::currentPath();
    QTemporaryDir config_;
    QTemporaryDir files_;
    je::ProjectLayout project_;
};

QTEST_MAIN(TestProjectStructure)
#include "test_project_structure.moc"
