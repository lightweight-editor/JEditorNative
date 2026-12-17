#include "core/RopeBridge.h"

#include "core/BackgroundTasks.h"
#include "core/RefactorItems.h"
#include "core/RefactorPlan.h"
#include <QCryptographicHash>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QProcess>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 60000;

QString python() {
    return qEnvironmentVariable("JEDITOR_TEST_PYTHON");
}

bool hasRope() {
    QProcess process;
    process.start(python(), {"-c", "import rope"});
    return process.waitForFinished(kTimeoutMs) && process.exitCode() == 0;
}

void write(const QString& path, const QByteArray& text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(text);
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// 等待背景的 rope 結果；失敗時 QTRY 會記下並提早離開 / Wait for the background rope result; QTRY records a failure.
void runAndWait(je::RefactorRunner& runner, const je::RefactorRequest& request, je::RefactorResult& result) {
    bool done = false;
    QObject context;
    runner.run(python(), request, &context, [&](const je::RefactorResult& value) {
        result = value;
        done = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(done, kTimeoutMs);
}

}  // namespace

class TestRefactorIntegration : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        if (python().isEmpty() || !hasRope()) {
            QSKIP("rope is not importable by JEDITOR_TEST_PYTHON");
        }
    }

    void copyRejectsDescendantsConflictsAndCancellation() {
        QTemporaryDir root;
        const QString folder = root.filePath("src");
        const QString target = root.filePath("new/sub/copy");
        const QByteArray bytes(1024 * 1024 + 10, 'a');
        write(folder + "/nested/.hidden", bytes);
        std::atomic_bool cancel{true};
        QVERIFY(!je::copyRefactorItem(root.path(), folder, target, cancel));
        QVERIFY(!QFile::exists(root.filePath("new")));
        cancel.store(false);
        QVERIFY(!je::copyRefactorItem(root.path(), folder, folder + "/child", cancel));
        QVERIFY(!je::copyRefactorItem(root.path(), folder, root.filePath("../outside"), cancel));
        QVERIFY(je::copyRefactorItem(root.path(), folder, target, cancel));
        QCOMPARE(read(target + "/nested/.hidden"), bytes);
        const auto original = je::inspectRefactorItem(root.path(), folder, cancel);
        QVERIFY(original && original->directory);
        write(folder + "/nested/.hidden", "updated");
        QVERIFY(original != je::inspectRefactorItem(root.path(), folder, cancel));
        QVERIFY(!je::copyRefactorItem(root.path(), folder, target, cancel));
        QCOMPARE(read(target + "/nested/.hidden"), bytes);
        QVERIFY(je::copyRefactorItem(root.path(), folder + "/nested/.hidden", root.filePath("new/file"), cancel));
        QCOMPARE(read(root.filePath("new/file")), QByteArray("updated"));
    }

    void analysisDoesNotWaitBehindUnrelatedGlobalPoolWork() {
        QTemporaryDir dir;
        const auto path = dir.filePath("app.py");
        write(path, "value: int = 3\n");
        auto* sharedPool = QThreadPool::globalInstance();
        const int previous = sharedPool->maxThreadCount();
        sharedPool->setMaxThreadCount(1);
        QSemaphore started;
        QSemaphore release;
        auto busy = QtConcurrent::run(sharedPool, [&] {
            started.release();
            release.acquire();
        });
        const auto restore = qScopeGuard([&] {
            release.release();
            busy.waitForFinished();
            sharedPool->setMaxThreadCount(previous);
        });
        QVERIFY(started.tryAcquire(1, 3000));
        je::RefactorRunner runner;
        std::optional<je::RefactorResult> result;
        runner.run(python(), {"type_at", dir.path(), path}, &runner,
                   [&](const je::RefactorResult& lookup) { result = lookup; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 3000);
        QCOMPARE(result->data.value("type").toString(), QString("int"));
    }

    void cancellingAnAnalysisRetiresTheTaskAndSuppressesLateResults() {
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "value = 42\nprint(value)\n");
        je::RefactorRunner runner;
        QObject context;
        auto& tasks = je::BackgroundTasks::instance();
        int called = 0;
        const je::RefactorRequest request{"inline", dir.path(), dir.filePath("app.py"), 1, 1, {}, {}};
        runner.run(python(), request, &context, [&](const je::RefactorResult&) { ++called; });
        QCOMPARE(tasks.active().size(), 1);
        tasks.cancel(tasks.active().first().id);
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
        QCOMPARE(called, 0);
        auto* detached = new QObject;
        runner.run(python(), request, detached, [&](const je::RefactorResult&) { ++called; });
        delete detached;
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
        QCOMPARE(called, 0);
    }

    void unsupportedOperationsAreNeverTreatedAsWrites() {
        const QByteArray reply = R"j({"operations":[{"op":"unknown","path":"app.py","text":"unexpected"}]})j";
        const auto result = je::parseRefactorResult(reply);
        QVERIFY(!result.error.isEmpty());
        QVERIFY(result.operations.isEmpty());
    }

    void extractVariableHandlesTextBeyondTheBasicPlane() {
        QTemporaryDir dir;
        // 😀 在 UTF-16 佔兩格，送給 rope 的位置要換成碼位 / 😀 is two UTF-16 units; positions sent to rope are code points.
        const QString text = QString::fromUtf8("def greet(name):\n    return '😀 ' + name.upper() + '!'\n");
        write(dir.filePath("app.py"), text.toUtf8());
        const int start = static_cast<int>(text.indexOf("name.upper()"));
        je::RefactorRequest request{"extract_variable", dir.path(), dir.filePath("app.py"),
                                    je::codePointOffset(text, start), je::codePointOffset(text, start + 12), "loud", {}};
        je::RefactorRunner runner;
        je::RefactorResult result;
        runAndWait(runner, request, result);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.operations.size(), 1);
        QVERIFY(result.operations[0].text.contains("loud = name.upper()"));
        QVERIFY(result.operations[0].text.contains("'😀 ' + loud + '!'"));
        QVERIFY(!QFileInfo::exists(dir.filePath(".ropeproject")));
    }

    void methodMovesPreviewChangesWithoutWriting() {
        QTemporaryDir dir;
        const QString path = dir.filePath("app.py");
        const QString text = "class Base: pass\nclass Child(Base):\n    def value(self): return 1\nclass Leaf(Child): pass\n";
        write(path, text.toUtf8());
        const int offset = static_cast<int>(text.indexOf("value"));
        je::RefactorRunner runner;
        je::RefactorResult result;
        for (const QString& kind : QStringList{"pull_up", "push_down", "make_function"}) {
            runAndWait(runner, {kind, dir.path(), path, offset, offset, {}, {}}, result);
            QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
            QCOMPARE(result.data.value("original").toString(), text);
            QCOMPARE(result.operations.size(), 1);
            const QString changed = result.operations.first().text;
            if (kind == "make_function") {
                QVERIFY(changed.contains("\ndef value(self): return 1\n"));
                QVERIFY(changed.contains("    value = value"));
            } else {
                QVERIFY(changed.contains("class Child(Base):\n    pass"));
                QVERIFY(changed.contains(kind == "pull_up" ? "class Base:\n    def value" : "class Leaf(Child):\n    def value"));
            }
        }
        const QString conflict = "class Base:\n    value = 1\nclass Child(Base):\n    def value(self): return 2\n";
        write(path, conflict.toUtf8());
        const int at = static_cast<int>(conflict.indexOf("def value"));
        runAndWait(runner, {"pull_up", dir.path(), path, at, at, {}, {}}, result);
        QVERIFY(result.error.contains("Name conflict"));
        QVERIFY(result.operations.isEmpty());
    }

    void renamingAModuleUpdatesItsImports() {
        QTemporaryDir dir;
        write(dir.filePath("pkg/__init__.py"), "");
        write(dir.filePath("pkg/geo.py"), "def area(w, h):\n    return w * h\n");
        write(dir.filePath("main.py"), "from pkg.geo import area\nprint(area(2, 3))\n");
        je::RefactorRunner runner;
        je::RefactorResult result;
        runAndWait(runner, {"rename_module", dir.path(), dir.filePath("pkg/geo.py"), 0, 0, "shapes", {}}, result);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        bool importUpdated = false;
        bool moved = false;
        for (const je::RefactorOperation& operation : result.operations) {
            importUpdated = importUpdated || operation.text.contains("from pkg.shapes import area");
            moved = moved || (operation.kind == je::RefactorOperation::Kind::Move && operation.target.endsWith("shapes.py"));
        }
        QVERIFY(importUpdated);
        QVERIFY(moved);
        // 輔助程式只算變更，不改檔 / The helper only computes changes; nothing is written.
        QVERIFY(QFileInfo::exists(dir.filePath("pkg/geo.py")));
    }

    void aCommitChecksTheEntirePreviewBeforeChangingAnything() {
        using State = je::RefactorCommit::State;
        QTemporaryDir dir;
        const auto path = dir.filePath("geometry.py");
        const auto target = dir.filePath("shapes.py");
        const auto caller = dir.filePath("main.py");
        const QByteArray content = "\xef\xbb\xbf" "from geometry import size\r\nprint(size)\n";
        write(path, "size = 2\n");
        write(caller, content);
        je::RefactorPlan plan{dir.path(), path};
        je::RefactorRunner runner;
        runAndWait(runner, {"rename_module", dir.path(), path, 0, 0, "shapes", {}}, plan.changes);
        QVERIFY2(plan.changes.error.isEmpty(), qPrintable(plan.changes.error));
        std::atomic_bool cancelled = true;
        QCOMPARE(je::commitRefactoring(plan, cancelled).state, State::Cancelled);
        QVERIFY(QFileInfo::exists(path));
        cancelled.store(false);
        write(target, "user file");
        QCOMPARE(je::commitRefactoring(plan, cancelled).state, State::Conflict);
        QCOMPARE(read(caller), content);
        QCOMPARE(read(target), QByteArray("user file"));
        QVERIFY(QFile::remove(target));
        write(caller, "# external edit");
        QCOMPARE(je::commitRefactoring(plan, cancelled).state, State::Conflict);
        QVERIFY(QFileInfo::exists(path));
        QCOMPARE(read(caller), QByteArray("# external edit"));
        write(caller, content);
        const auto applied = je::commitRefactoring(plan, cancelled);
        QCOMPARE(applied.state, State::Applied);
        QCOMPARE(read(target), QByteArray("size = 2\n"));
        QCOMPARE(read(caller), QByteArray(content).replace("geometry", "shapes"));
        QVERIFY(je::revertRefactoring(applied));
        QCOMPARE(read(caller), content);
        QCOMPARE(read(path), QByteArray("size = 2\n"));
        QVERIFY(!QFileInfo::exists(target));
    }

    void openContentHasADistinctUndoableRouteAndMismatchesRejectTheMove() {
        using State = je::RefactorCommit::State;
        QTemporaryDir dir;
        const auto source = dir.filePath("geometry.py");
        const auto caller = dir.filePath("main.py");
        write(source, "size = 2\n");
        write(caller, "from geometry import size\n");
        je::RefactorPlan plan{dir.path(), source};
        je::RefactorRunner runner;
        runAndWait(runner, {"rename_module", dir.path(), source, 0, 0, "shapes", {}}, plan.changes);
        std::atomic_bool cancel = false;
        plan.buffers.insert(je::pathKey(caller), "edited");
        QCOMPARE(je::commitRefactoring(plan, cancel).state, State::Conflict);
        QVERIFY(QFileInfo::exists(source));
        plan.buffers.insert(je::pathKey(caller), "from geometry import size\n");
        QCOMPARE(je::commitRefactoring(plan, cancel).state, State::Applied);
        QCOMPARE(read(caller), QByteArray("from geometry import size\n"));
        QVERIFY(QFileInfo::exists(dir.filePath("shapes.py")));
    }

    void transactionsRollbackOnlyTheirOwnVersion() {
        using State = je::RefactorCommit::State;
        using Kind = je::RefactorOperation::Kind;
        QTemporaryDir dir;
        QTemporaryDir outside;
        const auto path = dir.filePath("app.py");
        write(path, "x = 1\n");
        je::RefactorPlan plan{dir.path(), path};
        je::RefactorOperation rewrite;
        rewrite.path = path;
        rewrite.version = QCryptographicHash::hash("x = 1\n", QCryptographicHash::Sha256);
        rewrite.bytes = "x = 2\n";
        plan.changes.operations.append(rewrite);
        const auto occupied = dir.filePath("generated.py");
        plan.changes.operations.append({Kind::Create, occupied});
        plan.changes.operations.append({Kind::Create, occupied});
        std::atomic_bool cancel = false;
        QCOMPARE(je::commitRefactoring(plan, cancel).state, State::Conflict);
        QCOMPARE(read(path), QByteArray("x = 1\n"));
        QVERIFY(!QFileInfo::exists(occupied));
        plan.changes.operations.removeLast();
        plan.changes.operations.last().path = outside.filePath("app.py");
        QCOMPARE(je::commitRefactoring(plan, cancel).state, State::Conflict);
        QVERIFY(!QFileInfo::exists(outside.filePath("app.py")));
        plan.changes.operations.removeLast();
        const auto commit = je::commitRefactoring(plan, cancel);
        QCOMPARE(commit.state, State::Applied);
        write(path, "# changed after the commit");
        QVERIFY(!je::revertRefactoring(commit));
        QCOMPARE(read(path), QByteArray("# changed after the commit"));
    }

    void changeSignatureListsAndReordersArguments() {
        QTemporaryDir dir;
        write(dir.filePath("m.py"), "def area(w, h=2):\n    return w * h\n\nprint(area(3, 4))\n");
        je::RefactorRunner runner;
        je::RefactorResult signature;
        runAndWait(runner, {"signature", dir.path(), dir.filePath("m.py"), 5, 5, "", {}}, signature);
        QVERIFY2(signature.error.isEmpty(), qPrintable(signature.error));
        QCOMPARE(signature.data.value("arguments").toArray().size(), 2);
        const QJsonObject extra{{"changers", QJsonArray{QJsonObject{{"type", "reorder"}, {"order", QJsonArray{1, 0}}}}}};
        je::RefactorResult changed;
        runAndWait(runner, {"change_signature", dir.path(), dir.filePath("m.py"), 5, 5, "", extra}, changed);
        QVERIFY2(changed.error.isEmpty(), qPrintable(changed.error));
        QVERIFY(changed.operations.first().text.contains("print(area(4, 3))"));
    }

    void ropeErrorsComeBackAsMessages() {
        QTemporaryDir dir;
        write(dir.filePath("m.py"), "x = 1\n");
        je::RefactorRunner runner;
        je::RefactorResult result;
        runAndWait(runner, {"inline", dir.path(), dir.filePath("m.py"), 99, 99, "", {}}, result);
        QVERIFY(!result.error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestRefactorIntegration)
#include "test_refactor_integration.moc"
