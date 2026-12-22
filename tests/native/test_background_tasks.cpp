#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/ReplaceInFiles.h"
#include "core/TextSearch.h"
#include "syntax/SyntaxNavigation.h"
#include "ui/CodeEditor.h"
#include "ui/LocationsPanel.h"
#include "ui/MainWindow.h"
#include "ui/RefactorIntegration.h"
#include "ui/ReplaceJob.h"
#include "ui/SearchPanel.h"
#include "ui/TaskIndicator.h"

#include <QAction>
#include <QCryptographicHash>
#include <QFile>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtConcurrent/QtConcurrentRun>
#include <QtTest>

namespace {

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray version(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

je::ReplacementSpec replaceX() {
    return {QRegularExpression("x"), "changed", false};
}

}  // namespace

class TestBackgroundTasks final : public QObject {
    Q_OBJECT

private slots:
    void cleanup() {
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

    void independentTasksRetireWithTheirOwners() {
        auto& tasks = je::BackgroundTasks::instance();
        je::TaskIndicator indicator;
        QObject first;
        auto second = std::make_unique<QObject>();
        int cancelled = 0;
        const auto a = tasks.start(&first, "abc", [&] { ++cancelled; });
        const auto b = tasks.start(second.get(), "other", [&] { second.reset(); });
        tasks.update(a, 3, 10);
        tasks.update(b, 2, 5);
        QCOMPARE(tasks.active().size(), 2);
        QCOMPARE(tasks.active().first().done, 3);
        QTRY_COMPARE(indicator.findChildren<QProgressBar*>().size(), 2);
        QVERIFY(!indicator.isHidden());
        auto* cancel = indicator.findChild<QToolButton*>();
        QVERIFY(cancel);
        cancel->click();
        tasks.cancel(a);
        QCOMPARE(cancelled, 1);
        QVERIFY(tasks.active().first().cancelling);
        QVERIFY(!tasks.active().last().cancelling);
        tasks.cancel(b);
        QCOMPARE(tasks.active().size(), 1);
        tasks.finish(a);
        tasks.cancel(a);
        QCOMPARE(cancelled, 1);
        QTRY_VERIFY(indicator.isHidden());
    }

    void liveWorkerReportsProgressWhileGuiProcessesEvents() {
        auto& tasks = je::BackgroundTasks::instance();
        auto barrier = std::make_shared<QSemaphore>();
        QFutureWatcher<bool> watcher;
        const auto id = tasks.watch(&watcher, "pending", [barrier] { barrier->release(); });
        watcher.setFuture(QtConcurrent::run([barrier, gui = QThread::currentThread()](QPromise<bool>& promise) {
            promise.setProgressRange(0, 7);
            promise.setProgressValue(2);
            promise.addResult(QThread::currentThread() != gui && barrier->tryAcquire(1, 10000));
        }));
        QTRY_VERIFY(!tasks.active().isEmpty() && tasks.active().first().done == 2);
        QCOMPARE(tasks.active().first().total, 7);
        tasks.cancel(id);
        QTRY_VERIFY(watcher.isFinished());
        QVERIFY(watcher.result());
        QTRY_VERIFY(tasks.active().isEmpty());
    }

    void cancellationNeverPublishesPartialSearchOrIndex() {
        QTemporaryDir dir;
        QVERIFY(writeFile(dir.filePath("one.py"), "def x(): pass"));
        auto& tasks = je::BackgroundTasks::instance();
        je::FileIndex index;
        je::ProjectSearch search;
        je::SymbolIndex symbols;
        QSignalSpy ready(&index, &je::FileIndex::ready);
        QSignalSpy searchFinished(&search, &je::ProjectSearch::finished);
        QSignalSpy searchCancelled(&search, &je::ProjectSearch::cancelled);
        QSignalSpy indexed(&symbols, &je::SymbolIndex::ready);
        index.rebuild(dir.path());
        search.start(dir.path(), {"one.py"}, QRegularExpression("x"));
        QVERIFY(!symbols.ensure(dir.path(), {"one.py"}));
        QCOMPARE(tasks.active().size(), 3);
        for (auto task : tasks.active()) {
            tasks.cancel(task.id);
        }
        QTRY_VERIFY(tasks.active().isEmpty());
        QVERIFY(!index.isReady());
        QCOMPARE(ready.count(), 0);
        QCOMPARE(searchFinished.count(), 0);
        QCOMPARE(searchCancelled.count(), 1);
        QCOMPARE(indexed.count(), 0);
        index.rebuild(dir.path());
        QTRY_VERIFY(index.isReady());
        QCOMPARE(index.files(), QStringList{"one.py"});
        QVERIFY(!symbols.ensure(dir.path(), index.files()));
        QTRY_VERIFY(symbols.isReady());
        QCOMPARE(symbols.symbols().size(), 1);
        index.rebuild({});
        QVERIFY(!index.isReady());
        QVERIFY(index.files().isEmpty());
    }

    void safeDeleteStopsIfIndexIsCancelledOrProjectChanges() {
        QTemporaryDir root;
        QTemporaryDir other;
        const QString path = root.filePath("one.py");
        QVERIFY(writeFile(path, "x"));
        je::FileIndex index;
        QWidget window;
        je::RefactorIntegration::Hooks hooks;
        hooks.projectRoot = [&] { return index.root(); };
        hooks.fileIndex = &index;
        je::RefactorIntegration integration(&window, hooks);
        QSignalSpy message(&integration, &je::RefactorIntegration::message);
        index.rebuild(root.path());
        integration.onProjectTreeRequest("safe_delete", path);
        QCOMPARE(message.count(), 1);
        QTRY_VERIFY(index.isReady());
        auto& tasks = je::BackgroundTasks::instance();
        integration.onProjectTreeRequest("safe_delete", path);
        QCOMPARE(tasks.active().size(), 1);
        tasks.cancel(tasks.active().first().id);
        QTRY_VERIFY(tasks.active().isEmpty());
        integration.onProjectTreeRequest("safe_delete", path);
        index.rebuild(other.path());
        QTRY_VERIFY(index.isReady());
        QTRY_VERIFY(tasks.active().isEmpty());
        QVERIFY(!window.findChild<QMessageBox*>());
        index.rebuild(root.path());
        QTRY_VERIFY(index.isReady());
        integration.onProjectTreeRequest("safe_delete", path);
        QTRY_VERIFY(window.findChild<QMessageBox*>());
        index.rebuild(other.path());
        QTRY_VERIFY(!window.findChild<QMessageBox*>());
        QCOMPARE(readFile(path), QByteArray("x"));
    }

    void forceRefreshReindexesWithoutReloadingDirtyEditors() {
        QTemporaryDir root;
        QTemporaryDir config;
        const QString path = root.filePath("a.txt");
        QVERIFY(writeFile(path, "x"));
        const auto restore = qScopeGuard([cwd = QDir::currentPath(), settings = qgetenv("JEDITOR_CONFIG_DIR")] {
            QDir::setCurrent(cwd);
            qputenv("JEDITOR_CONFIG_DIR", settings);
        });
        qputenv("JEDITOR_CONFIG_DIR", config.path().toUtf8());
        je::MainWindow window;
        window.openProject(root.path());
        auto* index = window.findChild<je::FileIndex*>();
        QVERIFY(index);
        QTRY_VERIFY(index->isReady());
        auto* editor = window.openFile(path);
        QVERIFY(editor);
        QTRY_COMPARE(editor->currentText(), QString("x"));
        editor->insertPlainText("draft");
        QVERIFY(editor->document()->isModified());
        const QString draft = editor->currentText();
        QVERIFY(writeFile(root.filePath("later.py"), "pass"));
        const auto original = index->generation();
        for (auto* action : window.findChildren<QAction*>()) {
            if (action->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F5)) {
                action->trigger();
                break;
            }
        }
        QVERIFY(index->generation() > original);
        QTRY_VERIFY(index->isReady());
        QVERIFY(index->files().contains("later.py"));
        QCOMPARE(editor->currentText(), draft);
        QVERIFY(editor->document()->isModified());
        QCOMPARE(readFile(path), QByteArray("x"));
    }

    void renderingIsIncrementalAndOldBatchesCannotReappear() {
        je::LocationsPanel panel;
        auto* tree = panel.findChild<QTreeWidget*>();
        QVERIFY(tree);
        QList<je::LocationItem> rows;
        for (int i = 0; i < 3000; ++i) {
            rows.append({"a.py", i, 0, 1, "x"});
        }
        panel.setLocations("one", rows, {});
        QCOMPARE(tree->topLevelItemCount(), 1);
        QVERIFY(tree->topLevelItem(0)->childCount() < rows.size());
        panel.setLocations("two", {{"b.py", 1, 1, 1, "y"}}, {});
        QCoreApplication::processEvents();
        QCOMPARE(tree->topLevelItemCount(), 1);
        QCOMPARE(tree->topLevelItem(0)->text(0), QString("b.py"));
        QCOMPARE(tree->topLevelItem(0)->childCount(), 1);
        panel.setLocations("three", rows, {});
        QTRY_COMPARE(tree->topLevelItem(0)->childCount(), rows.size());
    }

    void matchesPreviewCapturesAndMixedEndings() {
        int count = 0;
        const auto result = je::replaceMatches("x-1\r\nx-2\nx-3", QRegularExpression(R"(^x-(?=(\d)$))"), "\\1:", true, &count);
        QCOMPARE(count, 3);
        QCOMPARE(result, QString("1:1\r\n2:2\n3:3"));
        QCOMPARE(je::replaceMatches("x\r\ny", QRegularExpression("x\\s+y"), "z", true, &count), QString("x\r\ny"));
        QCOMPARE(count, 0);
    }

    void diskReplacementChecksBothReadAndCommit() {
        QTemporaryDir dir;
        const auto path = dir.filePath("a.py");
        const QByteArray bytes = "\xEF\xBB\xBFx\r\nx\n";
        QVERIFY(writeFile(path, bytes));
        const auto hash = version(bytes);
        std::atomic_bool cancel = false;
        std::atomic_bool opened = false;
        const auto edit = je::prepareReplacement(path, hash, {}, replaceX(), cancel);
        QCOMPARE(edit.count, 2);
        QCOMPARE(edit.bytes, QByteArray("\xEF\xBB\xBF" "changed\r\nchanged\n"));
        opened.store(true);
        QVERIFY(!je::commitReplacement(path, hash, edit.bytes, cancel, opened));
        opened.store(false);
        cancel.store(true);
        QVERIFY(!je::commitReplacement(path, hash, edit.bytes, cancel, opened));
        cancel.store(false);
        QCOMPARE(readFile(path), bytes);
        QVERIFY(writeFile(path, "new"));
        QVERIFY(!je::commitReplacement(path, hash, edit.bytes, cancel, opened));
        QCOMPARE(je::prepareReplacement(path, hash, {}, replaceX(), cancel).count, 0);
        QCOMPARE(readFile(path), QByteArray("new"));
        QVERIFY(QFile::remove(path));
        QVERIFY(!je::commitReplacement(path, hash, edit.bytes, cancel, opened));
        QVERIFY(!QFileInfo::exists(path));
        const QByteArray invalid = "x\xC3";
        QVERIFY(writeFile(path, invalid));
        QCOMPARE(je::prepareReplacement(path, version(invalid), {}, replaceX(), cancel).count, 0);
    }

    void closedAndOpenFilesRespectVersionsAndUndo() {
        QTemporaryDir root;
        const auto disk = root.filePath("a.py");
        const auto unsaved = root.filePath("b.py");
        const auto stale = root.filePath("c.py");
        const auto newlyOpened = root.filePath("d.py");
        for (const auto& path : {disk, unsaved, stale, newlyOpened}) {
            QVERIFY(writeFile(path, "x"));
        }
        je::CodeEditor editor;
        editor.setPlainText("draft x x");
        je::CodeEditor changed;
        changed.setPlainText("x");
        je::ReplaceJob job;
        QSignalSpy done(&job, &je::ReplaceJob::finished);
        job.start({{disk, version("x"), {}, -1}, {unsaved, {}, &editor, editor.textRevision()},
                   {stale, {}, &changed, changed.textRevision()}, {newlyOpened, version("x"), {}, -1}},
                  replaceX(), [&](const QString& path) -> je::CodeEditor* {
                      if (path == unsaved) {
                          return &editor;
                      }
                      return path == disk ? nullptr : &changed;
                  });
        changed.setPlainText("draft changed since preview");
        QTRY_COMPARE(done.count(), 1);
        QCOMPARE(done.first().at(0).toInt(), 3);
        QCOMPARE(done.first().at(1).toStringList(), QStringList({stale, newlyOpened}));
        QCOMPARE(readFile(disk), QByteArray("changed"));
        QCOMPARE(readFile(unsaved), QByteArray("x"));
        QCOMPARE(readFile(newlyOpened), QByteArray("x"));
        QCOMPARE(editor.currentText(), QString("draft changed changed"));
        QCOMPARE(changed.currentText(), QString("draft changed since preview"));
        editor.undo();
        QCOMPARE(editor.currentText(), QString("draft x x"));
    }

    void cancelledReplacementNeverStartsTheNextFile() {
        QTemporaryDir root;
        const auto path = root.filePath("a.py");
        QVERIFY(writeFile(path, "x"));
        je::ReplaceJob job;
        QSignalSpy done(&job, &je::ReplaceJob::finished);
        job.start({{path, version("x"), {}, -1}}, replaceX(), {});
        auto& tasks = je::BackgroundTasks::instance();
        tasks.cancel(tasks.active().first().id);
        QTRY_COMPARE(done.count(), 1);
        QVERIFY(done.first().at(2).toBool());
        QCOMPARE(done.first().at(0).toInt(), 0);
        QCOMPARE(readFile(path), QByteArray("x"));
    }

    void partialCancellationCountsAppliedEditsOnly() {
        je::CodeEditor editor;
        editor.setPlainText("x");
        QTemporaryDir root;
        const auto path = root.filePath("a.py");
        QVERIFY(writeFile(path, "x"));
        je::ReplaceJob job;
        QSignalSpy done(&job, &je::ReplaceJob::finished);
        connect(&editor, &je::CodeEditor::textChanged, &job, &je::ReplaceJob::cancel);
        job.start({{"draft", {}, &editor, editor.textRevision()}, {path, version("x"), {}, -1}},
                  replaceX(), [&](const QString& name) { return name == "draft" ? &editor : nullptr; });
        QTRY_COMPARE(done.count(), 1);
        QVERIFY(done.first().at(2).toBool());
        QCOMPARE(done.first().at(0).toInt(), 1);
        QCOMPARE(editor.currentText(), QString("changed"));
        QCOMPARE(readFile(path), QByteArray("x"));
    }

    void workspaceChangesRespectDiskCopiesAndUndoInEditors() {
        QTemporaryDir root;
        const QString path = root.filePath("disk.py");
        const QByteArray bom("\xef\xbb\xbf");
        QVERIFY(writeFile(path, bom + "x\r\nz\n"));
        const QString open = root.filePath("buffer.py");
        je::CodeEditor editor;
        editor.setFilePath(open);
        editor.setPlainText("x\nz\n");
        je::ReplaceJob job;
        QSignalSpy done(&job, &je::ReplaceJob::finished);
        const QList<je::LspTextEdit> edits{{{{0, 0}, {0, 1}}, "long"}};
        std::atomic_bool cancel = false;
        const auto disk = je::prepareWorkspaceReplacement(path, std::nullopt, edits, cancel);
        QCOMPARE(disk.bytes, bom + "long\r\nz\n");
        QCOMPARE(disk.diskVersion, version(bom + "x\r\nz\n"));
        job.startWorkspace({{path, edits}, {open, edits}}, {&editor}, [&](const QString& file) {
            return file == open ? &editor : nullptr;
        });
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.first().at(1).toStringList().join(u','), QString());
        QCOMPARE(done.first().at(0).toInt(), 2);
        QCOMPARE(readFile(path), bom + "long\r\nz\n");
        QCOMPARE(editor.currentText(), QString("long\nz\n"));
        editor.undo();
        QCOMPARE(editor.currentText(), QString("x\nz\n"));
    }

    void staleOrUnwritableWorkspaceTargetsAreSkipped() {
        QTemporaryDir root;
        const QString path = root.filePath("disk.py");
        const QString missing = root.filePath("gone.py");
        const QString open = root.filePath("preview.py");
        const QString newer = root.filePath("newer.py");
        QVERIFY(writeFile(path, "x"));
        je::CodeEditor preview;
        preview.setFilePath(open);
        preview.setPlainText("x");
        preview.setReadOnly(true);
        je::CodeEditor current;
        current.setFilePath(newer);
        current.setPlainText("x");
        je::ReplaceJob job;
        QSignalSpy done(&job, &je::ReplaceJob::finished);
        const QList<je::LspTextEdit> edits{{{{0, 0}, {0, 1}}, "long"}};
        job.startWorkspace({{path, edits}, {open, edits}, {missing, edits}, {newer, edits}},
                           {&preview, &current}, [&](const QString& file) {
            return file == open ? &preview : file == newer ? &current : nullptr;
        });
        current.setPlainText("newer");
        job.openingFile(path);
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.first().at(0).toInt(), 0);
        QCOMPARE(done.first().at(1).toStringList().size(), 4);
        QVERIFY(!QFileInfo::exists(missing));
        QCOMPARE(readFile(path), QByteArray("x"));
        QCOMPARE(preview.currentText(), QString("x"));
        QCOMPARE(current.currentText(), QString("newer"));
    }

    void workspaceRangeChecksDoNotClampOrSplitSurrogates() {
        std::atomic_bool cancel = false;
        const auto prepare = [&](const QList<je::LspTextEdit>& edits) {
            return je::prepareWorkspaceReplacement({}, QString::fromUtf8("🎯ab\n"), edits, cancel);
        };
        QCOMPARE(prepare({{{{0, 2}, {0, 4}}, "yes"}}).text, QString::fromUtf8("🎯yes\n"));
        QCOMPARE(prepare({{{{0, 1}, {0, 3}}, "split"}}).count, 0);
        QCOMPARE(prepare({{{{0, 2}, {3, 3}}, "invalid"}}).count, 0);
        QCOMPARE(prepare({{{{0, 0}, {0, 4}}, "all"}, {{{0, 2}, {0, 3}}, "overlap"}}).count, 0);
        cancel.store(true);
        QCOMPARE(prepare({{{{0, 2}, {0, 3}}, "valid"}}).count, 0);
    }

    void fileOpeningInBackgroundPreventsDiskReplacement() {
        QTemporaryDir root;
        const auto path = root.filePath("a.py");
        QVERIFY(writeFile(path, "x"));
        je::ReplaceJob job;
        QSignalSpy done(&job, &je::ReplaceJob::finished);
        job.start({{path, version("x"), {}, -1}}, replaceX(), {});
        job.openingFile(path);
        QTRY_COMPARE(done.count(), 1);
        QCOMPARE(done.first().at(0).toInt(), 0);
        QCOMPARE(done.first().at(1).toStringList(), QStringList{path});
        QCOMPARE(readFile(path), QByteArray("x"));
    }

    void searchUsesUnsavedTextAndRejectsStalePreview() {
        QTemporaryDir dir;
        const auto path = dir.filePath("a.py");
        QVERIFY(writeFile(path, "different"));
        je::FileIndex index;
        index.rebuild(dir.path());
        QTRY_VERIFY(index.isReady());
        je::CodeEditor editor;
        editor.setPlainText("draft needle");
        je::SearchPanel panel(&index);
        panel.setOpenFiles([&] { return QStringList{path}; });
        panel.setEditorLookup([&](const QString&) { return &editor; });
        panel.focusReplace("needle");
        for (auto* field : panel.findChildren<QLineEdit*>()) {
            if (field->text() == "needle") {
                emit field->returnPressed();
            }
        }
        auto* tree = panel.findChild<QTreeWidget*>();
        QTRY_COMPARE(tree->topLevelItemCount(), 1);
        editor.setPlainText("changed needle");
        auto* button = panel.findChild<QToolButton*>("replaceAllInFiles");
        QVERIFY(button);
        button->click();
        auto* question = panel.findChild<QMessageBox*>();
        QVERIFY(question);
        question->button(QMessageBox::Yes)->click();
        QVERIFY(!panel.isEnabled());
        QTRY_VERIFY(panel.isEnabled());
        QCOMPARE(editor.currentText(), QString("changed needle"));
        QCOMPARE(readFile(path), QByteArray("different"));
    }
};

QTEST_MAIN(TestBackgroundTasks)
#include "test_background_tasks.moc"
