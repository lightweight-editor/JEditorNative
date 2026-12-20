#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/LspTypes.h"
#include "ui/CodeEditor.h"
#include "ui/RefactorDialogs.h"
#include "ui/RefactorIntegration.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QFile>
#include <QLineEdit>
#include <QListWidget>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

#include <functional>

namespace {

constexpr int kTimeoutMs = 30000;

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QAction* action(QMenu& menu, const QKeySequence& keys) {
    for (auto* item : menu.actions()) {
        if (item->shortcut() == keys) {
            return item;
        }
    }
    return nullptr;
}

// 和 MainWindow::editorForPath 一樣用 pathKey 比對：重構結果裡是解析連結後的路徑（macOS 的 /private/var/…）。
// Match by pathKey as MainWindow::editorForPath does: refactoring results carry resolved paths (/private/var/… on
// macOS).
std::function<je::CodeEditor*(const QString&)> editorAt(je::CodeEditor* editor, const QString& path) {
    return [editor, key = je::pathKey(path)](const QString& candidate) {
        return je::pathKey(candidate) == key ? editor : nullptr;
    };
}

}  // namespace

class TestRefactorUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        python_ = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python_)) {
            QSKIP("no test Python");
        }
        QProcess probe;
        probe.start(python_, {"-I", "-c", "import rope"});
        hasRope_ = probe.waitForFinished(kTimeoutMs) && probe.exitCode() == 0;
    }

    void convertingPackagesAdjustsOnlyRealRelativeImportsAfterPreview() {
        QTemporaryDir root;
        const auto folder = root.filePath("pkg/part");
        const auto module = root.filePath("pkg/part.py");
        const auto init = folder + "/__init__.py";
        QVERIFY(QDir().mkpath(root.filePath("pkg")));
        QVERIFY(writeFile(root.filePath("pkg/__init__.py"), ""));
        const QByteArray before = "\xEF\xBB\xBF# from . import ignored\r\nfrom .other import tool\ntext = 'from . import x'\r\n";
        auto after = before;
        after.replace(".other", "..other");
        QVERIFY(writeFile(module, before));
        QWidget window;
        je::RefactorIntegration integration(&window, setup(root));
        integration.onProjectTreeRequest("to_package", module);
        QVERIFY(!je::BackgroundTasks::instance().active().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::RefactorPreviewDialog*>(), kTimeoutMs);
        QCOMPARE(readFile(module), before);
        window.findChild<je::RefactorPreviewDialog*>()->accept();
        QTRY_COMPARE_WITH_TIMEOUT(readFile(init), after, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(je::BackgroundTasks::instance().active().isEmpty(), kTimeoutMs);
        integration.onProjectTreeRequest("to_module", folder);
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::RefactorPreviewDialog*>(), kTimeoutMs);
        window.findChild<je::RefactorPreviewDialog*>()->accept();
        QTRY_COMPARE_WITH_TIMEOUT(readFile(module), before, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(je::BackgroundTasks::instance().active().isEmpty(), kTimeoutMs);
        QVERIFY(!QFileInfo::exists(folder));
    }

    void copyingFoldersStagesHiddenFilesAndHonorsCancellation_data() {
        QTest::addColumn<bool>("cancel");
        QTest::newRow("copied") << false;
        QTest::newRow("cancelled") << true;
    }

    void copyingFoldersStagesHiddenFilesAndHonorsCancellation() {
        QFETCH(bool, cancel);
        QTemporaryDir root;
        const auto source = root.filePath("source");
        const auto target = root.filePath("copies/new");
        QVERIFY(QDir().mkpath(source + "/nested"));
        const QByteArray body(2 * 1024 * 1024, 'b');
        QVERIFY(writeFile(source + "/nested/.hidden", body));
        QWidget window;
        je::RefactorIntegration integration(&window, setup(root));
        auto& tasks = je::BackgroundTasks::instance();
        bool submitted = false;
        QTimer driver;
        connect(&driver, &QTimer::timeout, &window, [&] {
            if (auto* dialog = window.findChild<QInputDialog*>(); dialog && dialog->isVisible()) {
                driver.stop();
                dialog->setTextValue("copies/new");
                dialog->accept();
                submitted = !tasks.active().isEmpty();
                if (submitted && cancel) {
                    tasks.cancel(tasks.active().last().id);
                }
            }
        });
        driver.start(5);
        integration.onProjectTreeRequest("copy", source);
        QTRY_VERIFY_WITH_TIMEOUT(!driver.isActive(), kTimeoutMs);
        QVERIFY(submitted);
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
        if (cancel) {
            QVERIFY(!QFileInfo::exists(root.filePath("copies")));
        } else {
            QCOMPARE(readFile(target + "/nested/.hidden"), body);
        }
        QCOMPARE(readFile(source + "/nested/.hidden"), body);
    }

    void safeDeleteKeepsAChangedDefinitionWhileWaitingForConfirmation() {
        QTemporaryDir root;
        const auto source = root.filePath("app.py");
        QVERIFY(writeFile(source, "def old():\n    return 1\n"));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(source, nullptr));
        editor.goTo({0, 5});
        auto hooks = setup(root);
        hooks.currentEditor = [&] { return &editor; };
        hooks.lspFor = [](auto*) { return static_cast<je::EditorLsp*>(nullptr); };
        QWidget window;
        je::RefactorIntegration integration(&window, hooks);
        QMenu menu;
        integration.addRefactorActions(&menu);
        auto* remove = action(menu, QKeySequence(Qt::ALT | Qt::Key_Delete));
        QVERIFY(remove);
        const QString updated = "def new():\n    return 2\n";
        QTimer driver;
        connect(&driver, &QTimer::timeout, &window, [&] {
            if (auto* question = window.findChild<QMessageBox*>(); question && question->isVisible()) {
                driver.stop();
                editor.setPlainText(updated);
                question->button(QMessageBox::Yes)->click();
            }
        });
        driver.start(5);
        remove->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!driver.isActive(), kTimeoutMs);
        QCOMPARE(editor.currentText(), updated);
    }

    void generateMethodsOnWorkers_data() {
        QTest::addColumn<QString>("change");
        for (const auto& kind : QStringList{"apply", "edit", "cancel"}) {
            QTest::newRow(qPrintable(kind)) << kind;
        }
    }

    void generateMethodsOnWorkers() {
        QFETCH(QString, change);
        QTemporaryDir root;
        const auto source = root.filePath("app.py");
        const QByteArray original = "class Parent:\n    def size(self, n): return n\nclass Child(Parent): pass\n";
        QVERIFY(writeFile(source, original));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(source, nullptr));
        editor.goTo({2, 9});
        auto hooks = setup(root);
        hooks.currentEditor = [&] { return &editor; };
        hooks.lspFor = [](auto*) { return static_cast<je::EditorLsp*>(nullptr); };
        QWidget window;
        je::RefactorIntegration integration(&window, hooks);
        QMenu menu;
        integration.addCodeActions(&menu);
        auto* generate = action(menu, QKeySequence(Qt::CTRL | Qt::Key_O));
        QVERIFY(generate);
        QTimer driver;
        connect(&driver, &QTimer::timeout, &window, [&] {
            if (auto* dialog = window.findChild<je::MethodChooserDialog*>(); dialog && dialog->isVisible()) {
                driver.stop();
                auto* list = dialog->findChild<QListWidget*>();
                QVERIFY(list && list->count() == 1);
                list->item(0)->setCheckState(Qt::Checked);
                if (change == "edit") {
                    editor.setPlainText("class Other:\n    pass\n");
                }
                dialog->accept();
            }
        });
        driver.start(5);
        generate->trigger();
        auto& tasks = je::BackgroundTasks::instance();
        QVERIFY(!tasks.active().isEmpty());
        if (change == "cancel") {
            tasks.cancel(tasks.active().last().id);
            QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
            QVERIFY(driver.isActive());
        } else {
            QTRY_VERIFY_WITH_TIMEOUT(!driver.isActive(), kTimeoutMs);
            QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
        }
        if (change == "edit") {
            QCOMPARE(editor.currentText(), QString("class Other:\n    pass\n"));
            return;
        }
        if (change == "apply") {
            QVERIFY(editor.currentText().endsWith("class Child(Parent):\n    def size(self, n):\n        return super().size(n)\n"));
            editor.undo();
        }
        QCOMPARE(editor.currentText(), QString::fromUtf8(original));
    }

    void inputPromptsDoNotWaitAndDisappearOnProjectOrBufferChanges() {
        QTemporaryDir root;
        const auto source = root.filePath("shape.py");
        QVERIFY(writeFile(source, "def area(width): return width * 2\n"));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(source, nullptr));
        editor.goTo({0, 32});
        je::FileIndex index;
        index.rebuild(root.path());
        QTRY_VERIFY(index.isReady());
        auto hooks = setup(root);
        hooks.fileIndex = &index;
        hooks.currentEditor = [&] { return &editor; };
        QWidget window;
        je::RefactorIntegration integration(&window, hooks);
        QTimer guard;
        connect(&guard, &QTimer::timeout, &window, [&] {
            if (auto* dialog = window.findChild<QInputDialog*>()) {
                dialog->reject();
            }
        });
        guard.start(20);
        integration.onProjectTreeRequest("rename_module", source);
        guard.stop();
        auto* dialog = window.findChild<QInputDialog*>();
        QVERIFY(dialog && dialog->isVisible());
        index.rebuild({});
        QTRY_VERIFY(!window.findChild<QInputDialog*>());
        QMenu menu;
        integration.addRefactorActions(&menu);
        auto* introduce = action(menu, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_P));
        QVERIFY(introduce);
        guard.start(20);
        introduce->trigger();
        guard.stop();
        auto* bar = editor.findChild<je::ExtractionBar*>();
        QVERIFY(bar && !bar->isHidden());
        editor.insertPlainText("changed");
        QTRY_VERIFY(!editor.findChild<je::ExtractionBar*>());
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

    void typeMigrationAndOptionsHaveDistinctActions() {
        QTemporaryDir root;
        QWidget window;
        je::RefactorIntegration integration(&window, setup(root));
        QMenu menu;
        integration.addRefactorActions(&menu);
        QVERIFY(action(menu, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F6)));
        QVERIFY(action(menu, QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_O)));
    }

    void migrateReturnTypePreviewsTheRelatedFileAndKeepsTheEditorUndoable() {
        QTemporaryDir root;
        const auto source = root.filePath("api.py");
        const auto caller = root.filePath("app.py");
        const QByteArray code = "def size() -> int:\n    return 2\n";
        const QByteArray before = "from api import size\r\ncount: int = size()\r\n";
        QVERIFY(writeFile(source, code));
        QVERIFY(writeFile(caller, before));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(source, nullptr));
        editor.goTo({0, 5});
        auto hooks = setup(root);
        hooks.currentEditor = [&] { return &editor; };
        hooks.editorForPath = editorAt(&editor, source);
        QWidget window;
        je::RefactorIntegration integration(&window, hooks);
        QMenu menu;
        integration.addRefactorActions(&menu);
        auto* migration = action(menu, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F6));
        QVERIFY(migration);
        migration->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QDialog*>("typeMigration"), kTimeoutMs);
        auto* dialog = window.findChild<QDialog*>("typeMigration");
        auto* type = dialog->findChild<QLineEdit*>();
        QVERIFY(type);
        QCOMPARE(type->text(), QString("int"));
        type->setText("int | None");
        dialog->accept();
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::RefactorPreviewDialog*>(), kTimeoutMs);
        auto* preview = window.findChild<je::RefactorPreviewDialog*>();
        QCOMPARE(preview->findChild<QListWidget*>()->count(), 2);
        QCOMPARE(readFile(caller), before);
        preview->accept();
        QTRY_VERIFY_WITH_TIMEOUT(editor.currentText().contains("-> int | None:"), kTimeoutMs);
        QCOMPARE(readFile(caller), QByteArray("from api import size\r\ncount: int | None = size()\r\n"));
        QCOMPARE(readFile(source), code);
        editor.undo();
        QCOMPARE(editor.currentText(), QString::fromUtf8(code));
    }

    void inPlaceRefactoringOptionsAffectThePreviewAndReplaceMatchingExpressions() {
        if (!hasRope_) {
            QSKIP("rope is not installed");
        }
        QTemporaryDir root;
        const auto source = root.filePath("app.py");
        const QByteArray code = "def pair(n):\n    return n + 1, n + 1\n";
        QVERIFY(writeFile(source, code));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(source, nullptr));
        auto cursor = editor.textCursor();
        const int start = static_cast<int>(code.indexOf("n + 1"));
        cursor.setPosition(start);
        cursor.setPosition(start + 5, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        auto hooks = setup(root);
        hooks.currentEditor = [&] { return &editor; };
        hooks.editorForPath = editorAt(&editor, source);
        QWidget window;
        je::RefactorIntegration integration(&window, hooks);
        QMenu menu;
        integration.addRefactorActions(&menu);
        auto* options = action(menu, QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_O));
        QVERIFY(options);
        auto* extract = action(menu, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_V));
        QVERIFY(extract);
        extract->trigger();
        auto* name = editor.findChild<QLineEdit*>("refactorName");
        auto* panel = editor.findChild<QWidget*>("refactorOptions");
        QVERIFY(name && panel && panel->isHidden());
        options->trigger();
        QVERIFY(!panel->isHidden());
        panel->findChild<QCheckBox*>("similar")->setChecked(true);
        panel->findChild<QCheckBox*>("preview")->setChecked(true);
        name->setText("next_value");
        name->returnPressed();
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::RefactorPreviewDialog*>(), kTimeoutMs);
        QCOMPARE(editor.currentText(), QString::fromUtf8(code));
        window.findChild<je::RefactorPreviewDialog*>()->accept();
        QTRY_VERIFY_WITH_TIMEOUT(editor.currentText().contains("return next_value, next_value"), kTimeoutMs);
        editor.undo();
        QCOMPARE(editor.currentText(), QString::fromUtf8(code));
    }

    void changingAFileOrCancellingARename_data() {
        QTest::addColumn<QString>("change");
        for (const auto& kind : QStringList{"disk", "open", "cancel", "project", "accepted"}) {
            QTest::newRow(qPrintable(kind)) << kind;
        }
    }

    void changingAFileOrCancellingARename() {
        QFETCH(QString, change);
        if (!hasRope_) {
            QSKIP("rope is not installed");
        }
        QTemporaryDir root;
        const auto source = root.filePath("shape.py");
        const auto target = root.filePath("square.py");
        const auto caller = root.filePath("main.py");
        QVERIFY(writeFile(source, "value = 1\n"));
        QVERIFY(writeFile(caller, "from shape import value\n"));
        QWidget window;
        auto hooks = setup(root);
        je::FileIndex index;
        index.rebuild(root.path());
        QTRY_VERIFY(index.isReady());
        hooks.fileIndex = &index;
        int editCount = 0;
        hooks.applyEdits = [&](const je::WorkspaceEdits&, je::WorkspaceEditReply) { ++editCount; };
        je::RefactorIntegration integration(&window, hooks);
        QSignalSpy messages(&integration, &je::RefactorIntegration::message);
        QTimer driver;
        bool confirmed = false;
        connect(&driver, &QTimer::timeout, this, [&] {
            if (auto* input = window.findChild<QInputDialog*>(); input && input->isVisible()) {
                input->setTextValue("square");
                input->accept();
            }
            if (auto* preview = window.findChild<je::RefactorPreviewDialog*>(); preview && preview->isVisible()) {
                confirmed = true;
                if (change == "project") {
                    index.rebuild({});
                    return;
                }
                if (change == "disk") {
                    QVERIFY(writeFile(caller, "# concurrently saved\n"));
                }
                preview->accept();
                if (change == "open") {
                    integration.openingFile(caller);
                } else if (change == "cancel") {
                    auto& tasks = je::BackgroundTasks::instance();
                    const auto active = tasks.active();
                    QVERIFY(!active.isEmpty());
                    tasks.cancel(active.last().id);
                }
            }
            closeUnexpectedMessage(window);
        });
        driver.start(10);
        integration.onProjectTreeRequest("rename_module", source);
        QTRY_VERIFY_WITH_TIMEOUT(confirmed, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(je::BackgroundTasks::instance().active().isEmpty(), kTimeoutMs);
        if (change != "project") {
            QTRY_VERIFY_WITH_TIMEOUT(messages.size() >= 2, kTimeoutMs);
        }
        QCOMPARE(editCount, 0);
        const bool applied = change == "accepted";
        QCOMPARE(QFile::exists(source), !applied);
        QCOMPARE(QFile::exists(target), applied);
        if (applied) {
            QCOMPARE(readFile(caller), QByteArray("from square import value\n"));
        } else {
            QCOMPARE(readFile(caller), change == "disk" ? QByteArray("# concurrently saved\n")
                                                       : QByteArray("from shape import value\n"));
        }
    }

    void aDeferredSignatureLookupAbortsIfTheSourceChanges_data() {
        QTest::addColumn<bool>("rename");
        QTest::newRow("revision") << false;
        QTest::newRow("path") << true;
    }

    void aDeferredSignatureLookupAbortsIfTheSourceChanges() {
        QFETCH(bool, rename);
        QTemporaryDir root;
        const auto source = root.filePath("app.py");
        QVERIFY(writeFile(source, "def area(w, h): return w * h\n"));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(source, nullptr));
        auto hooks = setup(root);
        hooks.currentEditor = [&] { return &editor; };
        hooks.editorForPath = [&](const auto&) { return &editor; };
        std::function<void()> resume;
        hooks.saveAll = [&](auto callback) {
            resume = std::move(callback);
            return false;
        };
        QWidget window;
        je::RefactorIntegration integration(&window, hooks);
        QSignalSpy messages(&integration, &je::RefactorIntegration::message);
        QMenu menu;
        integration.addRefactorActions(&menu);
        auto* signature = action(menu, QKeySequence(Qt::CTRL | Qt::Key_F6));
        QVERIFY(signature);
        signature->trigger();
        QVERIFY(resume);
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
        if (rename) {
            editor.setFilePath(root.filePath("other.py"));
        } else {
            editor.setPlainText("new content");
        }
        resume();
        QCOMPARE(messages.count(), 1);
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
        QCOMPARE(editor.currentText(), rename ? QString("def area(w, h): return w * h\n") : QString("new content"));
    }

    void acceptedEditsUseTheOriginalBufferAndUndoInOneStep() {
        QTemporaryDir root;
        const auto source = root.filePath("app.py");
        const QByteArray code = "class Base: pass\nclass Child(Base):\n    def value(self): return 7\n";
        QVERIFY(writeFile(source, code));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(source, nullptr));
        editor.goTo({2, 8});
        auto hooks = setup(root);
        hooks.currentEditor = [&] { return &editor; };
        hooks.editorForPath = editorAt(&editor, source);
        std::function<void()> resume;
        hooks.saveAll = [&](auto callback) {
            resume = std::move(callback);
            return false;
        };
        QWidget window;
        je::RefactorIntegration integration(&window, hooks);
        QMenu menu;
        integration.addRefactorActions(&menu);
        QAction* pull = nullptr;
        for (auto* candidate : menu.actions()) {
            if (candidate->text().startsWith("Pull Members Up")) {
                pull = candidate;
            }
        }
        QVERIFY(pull);
        pull->trigger();
        QVERIFY(resume);
        editor.goTo({0, 0});
        resume();
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::RefactorPreviewDialog*>(), kTimeoutMs);
        window.findChild<je::RefactorPreviewDialog*>()->accept();
        QTRY_VERIFY_WITH_TIMEOUT(editor.currentText().startsWith("class Base:\n    def value"), kTimeoutMs);
        QCOMPARE(readFile(source), code);
        editor.undo();
        QCOMPARE(editor.currentText(), QString::fromUtf8(code));
    }

private:
    je::RefactorIntegration::Hooks setup(const QTemporaryDir& root) {
        je::RefactorIntegration::Hooks hooks;
        hooks.currentEditor = [] { return static_cast<je::CodeEditor*>(nullptr); };
        hooks.projectRoot = [path = root.path()] { return path; };
        hooks.interpreter = [this] { return python_; };
        hooks.editorForPath = [](const QString&) { return static_cast<je::CodeEditor*>(nullptr); };
        hooks.saveAll = [](std::function<void()>) { return true; };
        hooks.pathRenamed = [](const auto&, const auto&) {};
        return hooks;
    }

    static void closeUnexpectedMessage(QWidget& window) {
        if (auto* message = window.findChild<QMessageBox*>(); message && message->isVisible()) {
            message->reject();
            QFAIL(qPrintable(message->text()));
        }
    }

    QString python_;
    bool hasRope_ = false;
};

QTEST_MAIN(TestRefactorUi)
#include "test_refactor_ui.moc"
