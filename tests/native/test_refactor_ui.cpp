#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/LspTypes.h"
#include "ui/CodeEditor.h"
#include "ui/RefactorDialogs.h"
#include "ui/RefactorIntegration.h"

#include <QFile>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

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

}  // namespace

class TestRefactorUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        python_ = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python_)) {
            QSKIP("no test Python");
        }
    }

    void changingAFileOrCancellingARename_data() {
        QTest::addColumn<QString>("change");
        for (const auto& kind : QStringList{"disk", "open", "cancel", "project", "accepted"}) {
            QTest::newRow(qPrintable(kind)) << kind;
        }
    }

    void changingAFileOrCancellingARename() {
        QFETCH(QString, change);
        QProcess probe;
        probe.start(python_, {"-I", "-c", "import rope"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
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
        hooks.applyEdits = [&](const je::WorkspaceEdits&) { ++editCount; };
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

    void aDeferredSignatureLookupAbortsIfTheSourceChanges() {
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
        editor.setPlainText("new content");
        resume();
        QCOMPARE(messages.count(), 1);
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
        QCOMPARE(editor.currentText(), QString("new content"));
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
        hooks.editorForPath = [&](const auto& path) { return path == source ? &editor : nullptr; };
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
};

QTEST_MAIN(TestRefactorUi)
#include "test_refactor_ui.moc"
