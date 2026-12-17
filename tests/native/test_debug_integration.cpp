// 用真正的 debugpy 走一次除錯：停在中斷點、列出變數、逐步執行、求值、跑完。
// A real debugpy session: stop at a breakpoint, list variables, step, evaluate, run to the end.
// Skipped when the test interpreter cannot import debugpy.
#include "core/BreakpointStore.h"
#include "core/LspTypes.h"
#include "core/ProjectLayout.h"
#include "core/RunConfig.h"
#include "ui/DebugSession.h"

#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QRegularExpression>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 60000;
constexpr int kProbeTimeoutMs = 30000;

const char* const kScript =
    "def add(a, b):\n"
    "    total = a + b\n"
    "    return total\n"
    "\n"
    "items = [1, 2, 3]\n"
    "result = add(items[0], 5)\n"
    "print('result', result)\n";

constexpr int kBreakpointLine = 1;
constexpr int kNextLine = 2;

}  // namespace

class TestDebugIntegration : public QObject {
    Q_OBJECT

private:
    QTemporaryDir dir_;
    QString python_;
    QString script_;

    template <typename Predicate>
    static bool waitUntil(Predicate predicate) {
        return QTest::qWaitFor(predicate, kTimeoutMs);
    }

private slots:
    void initTestCase() {
        python_ = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python_.isEmpty() || !QFile::exists(python_)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QProcess probe;
        probe.start(python_, {"-c", "import debugpy"});
        if (!probe.waitForFinished(kProbeTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("debugpy is not installed for the test interpreter");
        }
        QVERIFY(dir_.isValid());
        script_ = dir_.filePath("sample.py");
        QFile file(script_);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(kScript);
    }

    void runAndDebugImportAttachedSources() {
        QTemporaryDir library;
        QFile helper(library.filePath("external_helper.py"));
        QVERIFY(helper.open(QIODevice::WriteOnly));
        helper.write("def value(): return 'import worked'\n");
        helper.close();
        QFile app(dir_.filePath("imports.py"));
        QVERIFY(app.open(QIODevice::WriteOnly));
        app.write("from external_helper import value\nprint(value())\n");
        app.close();
        je::ProjectLayout project(dir_.path());
        QVERIFY(project.mark(library.path(), je::FolderRole::Sources));
        const auto command = je::buildRunCommand(je::configForFile(app.fileName()), project, python_,
                                                 QProcessEnvironment::systemEnvironment());
        QProcess run;
        run.setWorkingDirectory(command.workingDirectory);
        run.setProcessEnvironment(command.environment);
        run.start(command.program, command.arguments);
        QVERIFY(run.waitForFinished(kProbeTimeoutMs));
        QCOMPARE(run.exitCode(), 0);
        QCOMPARE(run.readAllStandardOutput().trimmed(), QByteArray("import worked"));

        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QString output;
        connect(&session, &je::DebugSession::output, this, [&output](const QString& text, const QString&) { output += text; });
        QVERIFY(session.start({command.program, app.fileName(), {}, {}, command.workingDirectory, command.environment}));
        QVERIFY2(waitUntil([&] { return !finished.isEmpty(); }), qPrintable(session.errorOutput()));
        QVERIFY2(output.contains("import worked"), qPrintable(output));
    }

    void breakpointStepAndEvaluate() {
        je::BreakpointStore breakpoints;
        breakpoints.toggle(script_, kBreakpointLine);
        je::DebugSession session(&breakpoints);
        QSignalSpy reached(&session, &je::DebugSession::locationReached);
        QSignalSpy scopes(&session, &je::DebugSession::scopesChanged);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QString output;
        connect(&session, &je::DebugSession::output, this, [&output](const QString& text, const QString&) { output += text; });

        QVERIFY(session.start({python_, script_, {}, {}, dir_.path(), {}}));
        QVERIFY2(waitUntil([&] { return !reached.isEmpty(); }), qPrintable(session.errorOutput()));
        QCOMPARE(je::pathKey(reached.last().at(0).toString()), je::pathKey(script_));
        QCOMPARE(reached.last().at(1).toInt(), kBreakpointLine);
        QVERIFY(session.isPaused());
        QVERIFY(waitUntil([&] { return !scopes.isEmpty() && !scopes.last().at(0).value<QList<je::DebugVariable>>().isEmpty(); }));

        // 第一個範圍是區域變數：a 與 b 都在 / The first scope is the locals: a and b are there.
        const auto locals = scopes.last().at(0).value<QList<je::DebugVariable>>().first();
        QHash<QString, QString> values;
        bool fetched = false;
        session.fetchVariables(locals.reference, this, [&](const QList<je::DebugVariable>& variables) {
            for (const je::DebugVariable& variable : variables) {
                values.insert(variable.name, variable.value);
            }
            fetched = true;
        });
        QVERIFY(waitUntil([&] { return fetched; }));
        QCOMPARE(values.value("a"), QString("1"));
        QCOMPARE(values.value("b"), QString("5"));

        reached.clear();
        session.stepOver();
        QVERIFY(waitUntil([&] { return !reached.isEmpty(); }));
        QCOMPARE(reached.last().at(1).toInt(), kNextLine);
        QString evaluated;
        session.evaluate("total * 2", this, [&](bool ok, const QString& result) { evaluated = ok ? result : "error: " + result; });
        QVERIFY(waitUntil([&] { return !evaluated.isEmpty(); }));
        QCOMPARE(evaluated, QString("12"));

        session.resume();
        QVERIFY(waitUntil([&] { return !finished.isEmpty(); }));
        QCOMPARE(finished.last().at(0).toBool(), false);
        QVERIFY2(output.contains("result 6"), qPrintable(output));
        QVERIFY(!session.isActive());
    }

    void conditionsLogMessagesAndWatchesWork() {
        const QString loop = dir_.filePath("loop.py");
        QFile file(loop);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("total = 0\nfor i in range(10):\n    total += i\nprint('done', total)\n");
        file.close();
        constexpr int kLoopBody = 2;
        constexpr int kPrintLine = 3;
        je::BreakpointStore breakpoints;
        breakpoints.toggle(loop, kLoopBody);
        breakpoints.setOptions(loop, kLoopBody, {"i == 6", "", ""});
        breakpoints.toggle(loop, kPrintLine);
        breakpoints.setOptions(loop, kPrintLine, {"", "", "logged {total}"});
        je::DebugSession session(&breakpoints);
        QSignalSpy reached(&session, &je::DebugSession::locationReached);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QString output;
        connect(&session, &je::DebugSession::output, this, [&output](const QString& text, const QString&) { output += text; });
        QVERIFY(session.start({python_, loop, {}, {}, dir_.path(), {}}));
        QVERIFY2(waitUntil([&] { return session.isPaused() && session.currentFrame() >= 0; }), qPrintable(session.errorOutput()));
        QCOMPARE(reached.last().at(1).toInt(), kLoopBody);
        QString value;
        session.evaluateWatch("i * 2", this, [&value](bool, const QString& result) { value = result; });
        QVERIFY(waitUntil([&] { return !value.isEmpty(); }));
        QCOMPARE(value, QString("12"));
        // 記錄訊息的中斷點不停下來，程式直接跑完 / The logging breakpoint does not stop; the program runs to the end.
        session.resume();
        QVERIFY(waitUntil([&] { return !finished.isEmpty(); }));
        QCOMPARE(reached.size(), 1);
        QVERIFY2(output.contains("logged 45"), qPrintable(output));
        // 無緩衝的 print 分幾次寫出，記錄訊息可能夾在中間（"done" + "logged 45\n" + " 45"）：先拿掉它再比
        // Unbuffered print writes in pieces and the log message can land in between ("done" +
        // "logged 45\n" + " 45"): take it out before comparing.
        QString programOutput = output;
        programOutput.remove(QRegularExpression(QStringLiteral("logged 45\\r?\\n")));
        QVERIFY2(programOutput.contains("done 45"), qPrintable(output));
    }

    void stopEndsTheSession() {
        je::BreakpointStore breakpoints;
        breakpoints.toggle(script_, kBreakpointLine);
        je::DebugSession session(&breakpoints);
        QSignalSpy reached(&session, &je::DebugSession::locationReached);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QVERIFY(session.start({python_, script_, {}, {}, dir_.path(), {}}));
        QVERIFY(waitUntil([&] { return !reached.isEmpty(); }));
        session.stop();
        QVERIFY(waitUntil([&] { return !finished.isEmpty(); }));
        QVERIFY(!session.isActive());

        // 第二個工作階段停在中斷點時，第一個的強制結束期限不能把它關掉。
        // Keep the next session paused beyond the first adapter's forced shutdown deadline.
        constexpr int kPastStopTimeoutMs = 3400;
        reached.clear();
        finished.clear();
        QVERIFY(session.start({python_, script_, {}, {}, dir_.path(), {}}));
        QVERIFY(waitUntil([&] { return !reached.isEmpty(); }));
        QTest::qWait(kPastStopTimeoutMs);
        QVERIFY(session.isPaused());
        QVERIFY(finished.isEmpty());
        session.stop();
        QVERIFY(waitUntil([&] { return !finished.isEmpty(); }));
    }

    void missingDebugpyFailsToStart() {
        // 轉接器起不來時要回報 failedToStart，MainWindow 才會提議安裝 debugpy；
        // 用不存在的程式代替沒有 debugpy 的 Python。
        // An adapter that cannot start must report failedToStart so MainWindow offers to install
        // debugpy; a missing program stands in for a Python without debugpy.
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QVERIFY(!session.start({dir_.filePath("no-such-python.exe"), script_, {}, {}, dir_.path(), {}}));
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.at(0).at(0).toBool(), true);
    }
};

QTEST_MAIN(TestDebugIntegration)
#include "test_debug_integration.moc"
