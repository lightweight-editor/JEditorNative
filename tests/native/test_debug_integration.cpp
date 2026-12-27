// 用真正的 debugpy 走一次除錯：停在中斷點、列出變數、逐步執行、求值、跑完。
// A real debugpy session: stop at a breakpoint, list variables, step, evaluate, run to the end.
// Skipped when the test interpreter cannot import debugpy.
#include "core/BreakpointStore.h"
#include "core/FileIndex.h"
#include "core/LspTypes.h"
#include "core/ProjectLayout.h"
#include "core/RunConfig.h"
#include "ui/DebugPanel.h"
#include "ui/DebugSession.h"
#include "ui/SharedDebug.h"

#include <QDialog>
#include <QLineEdit>
#include <QFile>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTimer>
#include <QTreeWidget>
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

constexpr char kOrderedTests[] =
    "import pytest, sys\nstate = {'private@example.test': 'internal'}\n"
    "def test_prime():\n    state['currency'] = 'JPY'\n    cache = state\n"
    "    for i in range(2):\n        assert cache['currency'] == 'JPY' and sys.dont_write_bytecode\n    assert False\n"
    "@pytest.mark.parametrize('number', [1], ids=['a::b'])\n"
    "def test_target(number):\n    cache = state\n    assert cache['currency'] == 'TWD'\n";

bool cacheFieldLoaded(const je::DebugPanel& panel) {
    for (const auto& field : panel.loadedLocals(true)) {
        if (field.name == "cache['currency']") {
            return true;
        }
    }
    return false;
}

QTreeWidgetItem* variable(QTreeWidget* tree, const QString& name) {
    return tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive).value(0);
}

void checkStepDisclosure(je::SharedDebug& shared, je::DebugPanel& panel, const QString& root) {
    auto* second = shared.chooseStop(&panel, root);
    QVERIFY(second);
    auto* value = variable(second->findChild<QTreeWidget*>(), "cache['currency']");
    QVERIFY(value && value->text(2).contains("JPY"));
    QCOMPARE(value->text(1), value->text(2));
    QCOMPARE(value->text(3), je::SharedDebug::tr("Unchanged"));
    value->setCheckState(0, Qt::Checked);
    second->findChild<QPushButton*>("rememberStop")->click();
    QVERIFY(!second->findChild<QPlainTextEdit*>()->toPlainText().contains("a::b"));
    auto* fields = second->findChild<QTreeWidget*>();
    auto* key = variable(fields, "cache['private@example.test']");
    QVERIFY(key);
    fields->setCurrentItem(key);
    key->setCheckState(0, Qt::Checked);
    QVERIFY(!second->findChild<QPlainTextEdit*>()->toPlainText().contains("private@example.test"));
    second->findChild<QPushButton*>("maskValue")->click();
    QSignalSpy posted(&shared, &je::SharedDebug::stopChosen);
    second->findChild<QPushButton*>("addStop")->click();
    QCOMPARE(posted.size(), 1);
    QVERIFY(!posted.first().first().toString().contains("private@example.test"));
    QVERIFY(!posted.first().first().toString().contains("internal"));
}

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

    void childProcessesRunToTheEnd() {
        QFile app(dir_.filePath("workers.py"));
        QVERIFY(app.open(QIODevice::WriteOnly));
        app.write("import multiprocessing\n\n\ndef work(queue):\n    queue.put('from the child')\n\n\n"
                  "if __name__ == '__main__':\n"
                  "    queue = multiprocessing.Queue()\n"
                  "    child = multiprocessing.Process(target=work, args=(queue,))\n"
                  "    child.start()\n    print('received', queue.get())\n    child.join()\n");
        app.close();
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QString output;
        connect(&session, &je::DebugSession::output, this, [&output](const QString& text, const QString&) { output += text; });
        QVERIFY(session.start({python_, app.fileName(), {}, {}, dir_.path(), {}}));
        QVERIFY2(waitUntil([&] { return !finished.isEmpty(); }), qPrintable(output + session.errorOutput()));
        QVERIFY2(output.contains("received from the child"), qPrintable(output));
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

    void chooseOnlyLoadedValuesAndExpireOnResume() {
        QFile app(dir_.filePath("stops.py"));
        QVERIFY(app.open(QIODevice::WriteOnly));
        app.write("def add(a, b):\n    a += b\n    total = a\n    return total\nitems = [1]\nadd(items[0], 5)\n");
        app.close();
        je::BreakpointStore breakpoints;
        breakpoints.toggle(app.fileName(), kBreakpointLine);
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        je::SharedDebug shared(&session, &panel);
        QSignalSpy chosen(&shared, &je::SharedDebug::stopChosen);
        auto* locals = panel.findChild<QTabWidget*>()->currentWidget()->findChild<QTreeWidget*>();
        shared.begin();
        QVERIFY(session.start({python_, app.fileName(), {}, {}, dir_.path(), {}}));
        QVERIFY(waitUntil([&] { return variable(locals, "a") && variable(locals, "b"); }));
        auto* picker = shared.chooseStop(&panel, dir_.path());
        QVERIFY(picker);
        auto* fields = picker->findChild<QTreeWidget*>();
        auto* preview = picker->findChild<QPlainTextEdit*>();
        QVERIFY(fields && preview && variable(fields, "a") && variable(fields, "b"));
        QCOMPARE(preview->toPlainText().count(u'\n'), 1);
        QVERIFY(preview->toPlainText().contains("stops.py:2"));
        QVERIFY(preview->toPlainText().contains("breakpoint"));
        variable(fields, "a")->setCheckState(0, Qt::Checked);
        QVERIFY(preview->toPlainText().contains("a = […]"));
        fields->setCurrentItem(variable(fields, "a"));
        picker->findChild<QLineEdit*>("expectedType")->setText("int");
        picker->findChild<QLineEdit*>("expectedValue")->setText("2");
        QCOMPARE(variable(fields, "a")->text(5), je::SharedDebug::tr("Different value"));
        picker->findChild<QLineEdit*>("expectedType")->setText("str");
        QCOMPARE(variable(fields, "a")->text(5), je::SharedDebug::tr("Different type"));
        QVERIFY(!preview->toPlainText().contains("b = "));
        picker->findChild<QPushButton*>("rememberStop")->click();
        QVERIFY(shared.hasRememberedStop());
        QVERIFY(picker->findChild<QPlainTextEdit*>("localHistoryPreview")->toPlainText().contains("a = 1"));
        fields->setCurrentItem(variable(fields, "a"));
        picker->findChild<QPushButton*>("maskValue")->click();
        QVERIFY(!preview->toPlainText().contains("a = 1"));
        const QString expected = preview->toPlainText();
        const auto current = shared.stopCurrent();
        picker->findChild<QPushButton*>("addStop")->click();
        QCOMPARE(chosen.size(), 1);
        QCOMPARE(chosen.first().first().toString(), expected);
        QVERIFY(shared.clientControls() && current());

        session.stepOver();
        QVERIFY(waitUntil([&] { return variable(locals, "a") && variable(locals, "a")->text(1) == "6"; }));
        QVERIFY(!current());
        QPointer<QDialog> next = shared.chooseStop(&panel, dir_.path());
        QVERIFY(next);
        fields = next->findChild<QTreeWidget*>();
        QVERIFY(variable(fields, "a") && variable(fields, "b"));
        QCOMPARE(variable(fields, "a")->text(2), "1");
        QCOMPARE(variable(fields, "a")->text(3), je::SharedDebug::tr("Changed"));
        QVERIFY(variable(fields, "b")->text(2).isEmpty());
        QVERIFY(!next->findChild<QPlainTextEdit*>()->toPlainText().contains("a = 1"));
        QVERIFY(shared.clientControls());
        QCOMPARE(variable(fields, "a")->checkState(0), Qt::Unchecked);
        variable(fields, "a")->setCheckState(0, Qt::Checked);
        next->findChild<QPushButton*>("rememberStop")->click();
        QVERIFY(!next->findChild<QPlainTextEdit*>()->toPlainText().contains("a = 6"));
        session.selectFrame(1);
        QVERIFY(!next || !next->isVisible());
        QVERIFY(waitUntil([&] { return variable(locals, "items"); }));
        QPointer<QDialog> caller = shared.chooseStop(&panel, dir_.path());
        QVERIFY(caller);
        fields = caller->findChild<QTreeWidget*>();
        QVERIFY(variable(fields, "a"));
        QCOMPARE(variable(fields, "a")->text(2), "6");
        QCOMPARE(variable(fields, "a")->text(6), "1");
        QVERIFY(variable(fields, "a")->text(3).isEmpty());
        session.resume();
        QVERIFY(waitUntil([&] { return !session.isActive(); }));
        QVERIFY(!caller || !caller->isVisible());
        QVERIFY(!shared.hasRememberedStop());
    }

    void reorderedPytestStopsBeforeTheTargetWithoutTakingControl() {
        QProcess probe;
        probe.start(python_, {"-c", "import pytest"});
        if (!probe.waitForFinished(kProbeTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        QTemporaryDir project;
        QFile hook(project.filePath("conftest.py"));
        QVERIFY(hook.open(QIODevice::WriteOnly));
        hook.write("def pytest_collection_modifyitems(items):\n    items.reverse()\n");
        hook.close();
        QFile app(project.filePath("test_reverse.py"));
        QVERIFY(app.open(QIODevice::WriteOnly));
        app.write("def test_target():\n    open('target-ran', 'w').close()\n"
                  "def test_before():\n    raise RuntimeError('first failure')\n");
        app.close();
        je::BreakpointStore points;
        je::DebugSession session(&points);
        je::DebugPanel panel(&session);
        je::SharedDebug shared(&session, &panel);
        shared.setClientAvailable(true);
        auto* bar = shared.createBar(&panel);
        panel.addBar(bar);
        panel.show();
        QSignalSpy opened(&shared, &je::SharedDebug::failureActivated);
        je::DebugLaunch launch{python_, {}, "pytest", {"-q", "-x"}, project.path()};
        launch.orderedCases = {app.fileName() + "::test_target", app.fileName() + "::test_before"};
        launch.arguments += launch.orderedCases;
        launch.targetCase = 0;
        launch.exceptionFilters = je::failureFilters();
        QString output;
        connect(&session, &je::DebugSession::output, &panel, [&](const QString& text) { output += text; });
        QVERIFY(session.start(launch));
        QVERIFY(waitUntil([&] { return !session.isActive() || (session.pytestStep().number && session.currentFrame() >= 0); }));
        QVERIFY2(session.isPaused(), qPrintable(output + session.errorOutput()));
        const auto& step = session.pytestStep();
        QCOMPARE(step.number, 1);
        QVERIFY(step.reordered && !step.target);
        QCOMPARE(step.node, launch.orderedCases.last());
        auto* failure = bar->findChild<QPushButton*>("firstFailedStep");
        QVERIFY(failure && failure->isVisible());
        shared.handBack();
        QVERIFY(shared.clientControls());
        QVERIFY(!failure->isEnabled());
        failure->click();
        QVERIFY(opened.isEmpty() && !session.start(launch));
        shared.takeOver();
        failure->click();
        QCOMPARE(opened.size(), 1);
        QCOMPARE(je::pathKey(opened.first().first().toString()), je::pathKey(app.fileName()));
        QCOMPARE(opened.first().last().toInt(), 3);
        session.resume();
        QVERIFY(waitUntil([&] { return !session.isActive() || session.isPaused(); }));
        QVERIFY2(!session.isActive(), qPrintable(output + session.stopReason()));
        QVERIFY(!QFile::exists(project.filePath("target-ran")));
        QVERIFY(!bar->isVisible());
    }

    void orderedPytestStopsUseTheActualCaseAndPreviousFailure() {
        QProcess probe;
        probe.start(python_, {"-c", "import pytest"});
        if (!probe.waitForFinished(kProbeTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        QTemporaryDir project;
        QFile app(project.filePath("test_steps.py"));
        QVERIFY(app.open(QIODevice::WriteOnly));
        app.write(kOrderedTests);
        app.close();
        constexpr int repeat = 6;
        constexpr int firstFailure = 7;
        constexpr int target = 11;
        je::BreakpointStore points;
        points.toggle(app.fileName(), repeat);
        points.toggle(app.fileName(), target);
        je::DebugSession session(&points);
        je::DebugPanel panel(&session);
        je::SharedDebug shared(&session, &panel);
        auto* bar = shared.createBar(&panel);
        panel.addBar(bar);
        panel.resize(660, 460);
        panel.show();
        QSignalSpy opened(&shared, &je::SharedDebug::failureActivated);
        je::DebugLaunch launch{python_, {}, "pytest", {"-q"}, project.path()};
        launch.pythonArguments = {"-B"};
        launch.orderedCases = {app.fileName() + "::test_prime", app.fileName() + "::test_target[a::b]"};
        launch.arguments += launch.orderedCases;
        QString output;
        connect(&session, &je::DebugSession::output, &panel, [&](const QString& text) { output += text; });
        QVERIFY(session.start(launch));
        auto* step = bar->findChild<QLabel*>("pytestStep");
        auto* failure = bar->findChild<QPushButton*>("firstFailedStep");
        QVERIFY(step && failure);
        QVERIFY(waitUntil([&] { return !session.isActive() || (session.pytestStep().number && !panel.loadedLocals().isEmpty()); }));
        QVERIFY2(session.isPaused(), qPrintable(output + session.errorOutput()));
        QVERIFY(step->isVisible() && step->text().contains("test_steps.py::test_prime"));
        QCOMPARE(session.pytestStep().number, 1);
        QCOMPARE(session.pytestStep().hits, 1);
        QVERIFY(!failure->isVisible());
        session.resume();
        QVERIFY(waitUntil([&] { return session.pytestStep().hits == 2 && !panel.loadedLocals().isEmpty(); }));
        auto* locals = panel.findChild<QTabWidget*>()->currentWidget()->findChild<QTreeWidget*>();
        QVERIFY(variable(locals, "cache") && !cacheFieldLoaded(panel));
        variable(locals, "cache")->setExpanded(true);
        QTRY_VERIFY(cacheFieldLoaded(panel));
        auto* first = shared.chooseStop(&panel, project.path());
        QVERIFY(first);
        auto* field = variable(first->findChild<QTreeWidget*>(), "cache['currency']");
        QVERIFY(field);
        field->setCheckState(0, Qt::Checked);
        first->findChild<QPushButton*>("rememberStop")->click();
        session.resume();
        QVERIFY(waitUntil([&] { return session.pytestStep().number == 2 && cacheFieldLoaded(panel); }));
        QCOMPARE(session.pytestStep().hits, 1);
        QVERIFY(step->text().contains("test_steps.py::test_target[a::b]"));
        QVERIFY(failure->isVisible());
        failure->click();
        QCOMPARE(opened.size(), 1);
        QCOMPARE(je::pathKey(opened.first().first().toString()), je::pathKey(app.fileName()));
        QCOMPARE(opened.first().last().toInt(), firstFailure);
        checkStepDisclosure(shared, panel, project.path());
        session.stop();
        QVERIFY(waitUntil([&] { return !session.isActive(); }));
        QVERIFY(!shared.hasRememberedStop() && !bar->isVisible());
        QCOMPARE(session.pytestStep().number, 0);
    }

    void setValueChangesThePausedProgramAndIgnoresScopeRoots() {
        je::BreakpointStore breakpoints;
        breakpoints.toggle(script_, kBreakpointLine);
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        auto* tree = panel.findChild<QTabWidget*>()->currentWidget()->findChild<QTreeWidget*>();
        auto* global = panel.addAction("Next error", QKeySequence(Qt::Key_F2));
        QSignalSpy errors(global, &QAction::triggered);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QString output;
        connect(&session, &je::DebugSession::output, &panel, [&](const QString& text, const QString&) { output += text; });
        panel.show();
        QVERIFY(session.start({python_, script_, {}, {}, dir_.path(), {}}));
        QVERIFY(waitUntil([&] { return variable(tree, "a"); }));
        tree->setFocus();
        tree->setCurrentItem(variable(tree, "a")->parent());
        QTest::keyClick(tree, Qt::Key_F2);
        QCOMPARE(errors.size(), 0);
        QVERIFY(!panel.findChild<QInputDialog*>());

        tree->setCurrentItem(variable(tree, "a"));
        QTest::keyClick(tree, Qt::Key_F2);
        auto* dialog = panel.findChild<QInputDialog*>();
        QVERIFY(dialog && dialog->isVisible() && !dialog->isModal());
        QCOMPARE(dialog->textValue(), "1");
        dialog->setTextValue("7");
        dialog->accept();
        QTRY_VERIFY(variable(tree, "a") && variable(tree, "a")->text(1) == "7");
        QCOMPARE(variable(tree, "a")->toolTip(1), "7");
        QCOMPARE(errors.size(), 0);
        session.resume();
        QVERIFY(waitUntil([&] { return !finished.isEmpty(); }));
        QVERIFY2(output.contains("result 12"), qPrintable(output));
    }

    void changingFramesRetiresEditorsAndMenus() {
        je::BreakpointStore breakpoints;
        breakpoints.toggle(script_, kBreakpointLine);
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        auto* tree = panel.findChild<QTabWidget*>()->currentWidget()->findChild<QTreeWidget*>();
        QSignalSpy finished(&session, &je::DebugSession::finished);
        panel.show();
        QVERIFY(session.start({python_, script_, {}, {}, dir_.path(), {}}));
        QVERIFY(waitUntil([&] { return variable(tree, "a"); }));
        tree->setFocus();
        tree->setCurrentItem(variable(tree, "a"));
        QTimer::singleShot(0, &panel, [&panel] {
            if (auto* dialog = panel.findChild<QInputDialog*>(); dialog && dialog->isModal()) {
                dialog->reject();
            }
        });
        QTest::keyClick(tree, Qt::Key_F2);
        QPointer<QInputDialog> dialog = panel.findChild<QInputDialog*>();
        QVERIFY(dialog && dialog->isVisible());
        dialog->setTextValue("42");
        session.selectFrame(1);
        QVERIFY(!dialog || !dialog->isVisible());
        if (dialog) {
            dialog->accept();
        }
        QVERIFY(waitUntil([&] { return variable(tree, "items"); }));
        tree->customContextMenuRequested(tree->visualItemRect(variable(tree, "items")).center());
        QPointer<QMenu> menu = tree->findChild<QMenu*>();
        QVERIFY(menu && menu->isVisible());
        session.selectFrame(0);
        QVERIFY(!menu || !menu->isVisible());
        QVERIFY(waitUntil([&] { return variable(tree, "a"); }));
        QCOMPARE(variable(tree, "a")->text(1), "1");
        session.stop();
        QVERIFY(waitUntil([&] { return !finished.isEmpty(); }));
    }

    void jumpToTypeOpensTheClass_data() {
        QTest::addColumn<bool>("imported");
        QTest::newRow("in the current frame") << false;
        QTest::newRow("in an imported module") << true;
    }

    void jumpToTypeOpensTheClass() {
        QFETCH(bool, imported);
        QTemporaryDir project;
        const QByteArray definition = "# example\nclass Example:\n    pass\n";
        QFile library(project.filePath("library.py"));
        if (imported) {
            QVERIFY(library.open(QIODevice::WriteOnly));
            library.write(definition);
            library.close();
        }
        QFile script(project.filePath("types_sample.py"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(imported ? QByteArray("from library import Example\n") : definition);
        script.write("item = Example()\nprint(item)\n");
        script.close();
        je::FileIndex index;
        index.rebuild(project.path());
        QTRY_VERIFY(index.isReady());
        je::BreakpointStore breakpoints;
        breakpoints.toggle(script.fileName(), imported ? 2 : 4);
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session, nullptr, &index);
        auto* tree = panel.findChild<QTabWidget*>()->currentWidget()->findChild<QTreeWidget*>();
        auto* global = panel.addAction("New window", QKeySequence(Qt::SHIFT | Qt::Key_F4));
        QSignalSpy windows(global, &QAction::triggered);
        QSignalSpy source(&panel, &je::DebugPanel::locationActivated);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        panel.show();
        QVERIFY(session.start({python_, script.fileName(), {}, {}, project.path(), {}}));
        QVERIFY(waitUntil([&] { return variable(tree, "item"); }));
        tree->setFocus();
        tree->setCurrentItem(variable(tree, "item"));
        QTest::keyClick(tree, Qt::Key_F4, Qt::ShiftModifier);
        QCOMPARE(windows.size(), 0);
        QTRY_COMPARE(source.size(), 1);
        QCOMPARE(je::pathKey(source.first().at(0).toString()), je::pathKey(imported ? library.fileName() : script.fileName()));
        QCOMPARE(source.first().at(1).toInt(), 1);
        session.stop();
        QVERIFY(waitUntil([&] { return !finished.isEmpty(); }));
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

    void outputFloodPreservesBreakpointsAndFinalText() {
        QFile script(dir_.filePath("output.py"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("print('x' * 720000)\nprint('line\\n' * 25000)\nprint('debug-tail')\n");
        script.close();
        je::BreakpointStore breakpoints;
        breakpoints.toggle(script.fileName(), 2);
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        auto* console = panel.findChild<QPlainTextEdit*>();
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QVERIFY(session.start({python_, script.fileName(), {}, {}, dir_.path(), {}}));
        QVERIFY(waitUntil([&] { return session.isPaused() && session.currentFrame() >= 0; }));
        QCOMPARE(session.frames().first().line, 2);
        session.resume();
        QVERIFY(waitUntil([&] { return !finished.isEmpty(); }));
        QVERIFY(console->toPlainText().contains("debug-tail"));
        QVERIFY(console->document()->characterCount() <= 512 * 1024);
        QVERIFY(console->blockCount() <= je::DebugPanel::kMaxConsoleLines);
        for (auto line = console->document()->begin(); line.isValid(); line = line.next()) {
            QVERIFY(line.length() - 1 <= 16 * 1024);
        }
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
