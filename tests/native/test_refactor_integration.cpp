#include "core/RopeBridge.h"

#include "core/BackgroundTasks.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QProcess>
#include <QSignalSpy>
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
