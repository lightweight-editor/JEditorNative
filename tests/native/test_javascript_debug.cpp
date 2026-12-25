#include "core/BreakpointStore.h"
#include "core/DapClient.h"
#include "core/JavaScriptDebug.h"
#include "core/LspTypes.h"
#include "ui/CodeEditor.h"
#include "ui/DebugPanel.h"
#include "ui/DebugSession.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTimer>
#include <QTreeWidget>
#include <QtTest>

#include <algorithm>
#include <memory>

namespace {

// 條件成立就立刻繼續；上限放寬，電腦忙碌時才不會誤報
// Waits end as soon as the condition holds; the limit is generous so that a busy computer is not reported as a failure.
constexpr int kTimeoutMs = 30000;

QAction* actionNamed(je::MainWindow& window, const QString& title) {
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->text().remove(u'&') == title) {
            return action;
        }
    }
    return nullptr;
}

bool saveScript(const QString& path, QByteArrayView source) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(source.data(), source.size()) == source.size() && file.commit();
}

// 假的 node：只用來測試路徑選擇，不會被執行 / A fake node, only for path selection; it never runs.
QString fakeNode(const QString& directory) {
#ifdef Q_OS_WIN
    const auto path = QDir(directory).filePath("node.exe");
#else
    const auto path = QDir(directory).filePath("node");
#endif
    if (!QDir().mkpath(directory) || !saveScript(path, "")) {
        return {};
    }
    QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::ExeOwner | QFileDevice::ExeUser);
    return path;
}

QByteArray embeddedAdapter() {
    QFile file(QStringLiteral(":/debugger/JavaScriptAdapter.cjs"));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray fileBytes(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

const char kScript[] =
    "function add(a, b) {\n"
    "    let value = a + b;\n"
    "    const box = {amount: value};\n"
    "    value = box.amount + 1;\n"
    "    return value;\n"
    "}\n"
    "const answer = add(2, 3);\n"
    "console.log('node-result', answer);\n";

constexpr int kBreakLine = 3;

int closeWhileRunning(QApplication& app, const QString& script) {
    auto* breakpoints = new je::BreakpointStore(&app);
    auto* session = new je::DebugSession(breakpoints, &app);
    je::DebugLaunch launch;
    launch.adapter = je::DebugLaunch::Adapter::Node;
    launch.program = script;
    launch.workingDirectory = QFileInfo(script).absolutePath();
    QObject::connect(session, &je::DebugSession::output, &app, [](const QString& text) {
        if (text.contains("ready")) {
            QCoreApplication::exit(0);
        }
    });
    QTimer::singleShot(kTimeoutMs, &app, [] { QCoreApplication::exit(1); });
    return session->start(launch) ? app.exec() : 2;
}

}  // namespace

class TestJavaScriptDebug : public QObject {
    Q_OBJECT

private:
    QTemporaryDir settings_;
    QTemporaryDir project_;
    QString source_;
    bool nodeAvailable_ = false;

    je::DebugLaunch nodeLaunch(const QString& path) const {
        je::DebugLaunch launch;
        launch.adapter = je::DebugLaunch::Adapter::Node;
        launch.workingDirectory = project_.path();
        launch.program = path;
        return launch;
    }

    static QList<je::DebugVariable> variables(je::DebugSession* session, int reference) {
        auto result = std::make_shared<QList<je::DebugVariable>>();
        session->fetchVariables(reference, session, [result](const auto& values) { *result = values; });
        const bool received = QTest::qWaitFor([&] { return !result->isEmpty(); }, kTimeoutMs);
        return received ? *result : QList<je::DebugVariable>();
    }

    static void checkChromePause(je::DebugSession* session, QSignalSpy& stopped, const QSignalSpy& scopes) {
        QVERIFY(session->isPaused());
        QCOMPARE(stopped.size(), 1);
        QCOMPARE(stopped.first().at(1).toInt(), kBreakLine);
        const auto frames = session->frames();
        QCOMPARE(frames.size(), 1);
        QCOMPARE(frames.first().column, 4);
        const auto scope = scopes.last().first().value<QList<je::DebugVariable>>();
        QVERIFY(!scope.isEmpty());
        const auto locals = variables(session, scope.first().reference);
        QCOMPARE(locals.size(), 2);
        QCOMPARE(locals[0].value, "5");
        QVERIFY(locals[1].readOnly);
        QString watch;
        session->evaluateWatch("value + 2", session, [&](bool, const QString& value) { watch = value; });
        QTRY_COMPARE_WITH_TIMEOUT(watch, "7", kTimeoutMs);
        session->stepOver();
        QTRY_COMPARE_WITH_TIMEOUT(stopped.size(), 2, kTimeoutMs);
        QCOMPARE(stopped.last().at(1).toInt(), kBreakLine + 1);
        session->stop();
    }

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid() && project_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
        qunsetenv("NODE_OPTIONS");
        qunsetenv("NODE_PATH");
        source_ = project_.filePath("add 雪.mjs");
        QVERIFY(saveScript(source_, kScript));
        const auto node = QStandardPaths::findExecutable("node");
        if (!node.isEmpty()) {
            QProcess probe;
            probe.start(node, {"-e", "process.exit(typeof WebSocket === 'function' ? 0 : 1)"});
            nodeAvailable_ = probe.waitForFinished(kTimeoutMs) && probe.exitCode() == 0;
        }
    }

    void adapterRunsFromAVerifiedPrivateFile() {
        const auto path = je::javaScriptAdapterScriptPath();
        QVERIFY(!path.isEmpty());
        const auto source = embeddedAdapter();
        QVERIFY(source.size() > 0);
        QCOMPARE(fileBytes(path), source);
        QVERIFY(QFileInfo(path).absolutePath().section(u'/', -1).startsWith("jeditor-js-"));
        QVERIFY(saveScript(path, "process.exit(3);\n"));
        QCOMPARE(je::javaScriptAdapterScriptPath(), path);
        QCOMPARE(fileBytes(path), source);
        QVERIFY(QFile::remove(path));
        QCOMPARE(je::javaScriptAdapterScriptPath(), path);
        QCOMPARE(fileBytes(path), source);
        const auto node = QCoreApplication::applicationFilePath();
        const auto prepared = je::prepareJavaScriptAdapter(node, project_.path(), {});
        QCOMPARE(prepared.error, je::JavaScriptAdapterLaunch::Error::None);
        QCOMPARE(prepared.command, QStringList({node, "--", QDir::toNativeSeparators(path)}));
    }

    void nodeLookupSkipsProjectFoldersAndRejectsBadChoices() {
        QTemporaryDir outside;
        const auto inProject = fakeNode(project_.filePath("node_modules/.bin"));
        const auto onPath = fakeNode(outside.filePath("nodejs"));
        QVERIFY(!inProject.isEmpty() && !onPath.isEmpty());
        const QStringList entries{".", project_.path(), QFileInfo(inProject).absolutePath(),
                                  QStringLiteral("\"%1\"").arg(QFileInfo(onPath).absolutePath())};
        const auto path = entries.join(QDir::listSeparator());
        QCOMPARE(je::pathKey(je::findNodeOnPath(path, project_.path())), je::pathKey(onPath));
        QVERIFY(je::findNodeOnPath(QFileInfo(inProject).absolutePath(), project_.path()).isEmpty());
        QCOMPARE(je::pathKey(je::findNodeOnPath(QFileInfo(inProject).absolutePath(), outside.path())),
                 je::pathKey(inProject));
        using Error = je::JavaScriptAdapterLaunch::Error;
        QCOMPARE(je::prepareJavaScriptAdapter({}, project_.path(), {}).error, Error::NodeMissing);
        QCOMPARE(je::prepareJavaScriptAdapter("node", project_.path(), path).error, Error::NodeInvalid);
        QCOMPARE(je::prepareJavaScriptAdapter(outside.filePath("missing/node.exe"), {}, path).error, Error::NodeInvalid);
        QCOMPARE(je::prepareJavaScriptAdapter(QFileInfo(onPath).absolutePath(), {}, path).error, Error::NodeInvalid);
#ifdef Q_OS_WIN
        const auto batch = outside.filePath("node.cmd");
        QVERIFY(saveScript(batch, "@echo off\r\n"));
        QVERIFY(!je::isUsableNodeExecutable(batch));
#endif
        QVERIFY(je::isUsableNodeExecutable(onPath));
        QVERIFY(QDir(project_.filePath("node_modules")).removeRecursively());
    }

    void chosenNodeIsUsedAndAStartCanBeStoppedWhilePreparing() {
        je::setNodeExecutableSetting("  ");
        QVERIFY(je::nodeExecutableSetting().isEmpty());
        QTemporaryDir outside;
        const auto missing = QDir::toNativeSeparators(outside.filePath("missing/node.exe"));
        je::setNodeExecutableSetting(QStringLiteral(" %1 ").arg(missing));
        QCOMPARE(je::nodeExecutableSetting(), missing);
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QString output;
        connect(&session, &je::DebugSession::output, this, [&](const QString& text) { output += text; });
        QVERIFY(session.start(nodeLaunch(source_)));
        QVERIFY(session.isActive());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QVERIFY(finished.first().first().toBool());
        QVERIFY2(output.contains(missing), qPrintable(output));
        QVERIFY(!session.isActive());
        QVERIFY(session.start(nodeLaunch(source_)));
        session.stop();
        QCOMPARE(finished.size(), 2);
        QVERIFY(!finished.last().first().toBool());
        QVERIFY(!session.isActive());
        QTest::qWait(200);
        QCOMPARE(finished.size(), 2);
        QVERIFY(!session.isActive());
        je::setNodeExecutableSetting({});
    }

    void nodeInterpreterDialogAcceptsOnlyExecutables() {
        QTemporaryDir outside;
        const auto node = fakeNode(outside.filePath("bin"));
        QVERIFY(!node.isEmpty());
        je::MainWindow window;
        auto* choose = actionNamed(window, "Node.js Interpreter…");
        QVERIFY(choose);
        choose->trigger();
        auto* dialog = window.findChild<QDialog*>("nodeInterpreter");
        QVERIFY(dialog);
        auto* path = dialog->findChild<QLineEdit*>();
        auto* ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        QVERIFY(path && ok && ok->isEnabled());
        path->setText(outside.filePath("bin/missing.exe"));
        QVERIFY(!ok->isEnabled());
        path->setText(QFileInfo(node).absolutePath());
        QVERIFY(!ok->isEnabled());
        path->setText(QDir::toNativeSeparators(node));
        QVERIFY(ok->isEnabled());
        ok->click();
        QCOMPARE(je::nodeExecutableSetting(), QDir::toNativeSeparators(node));
        je::setNodeExecutableSetting({});
    }

    void debugCurrentFileRunsJavaScriptInNode() {
        if (!nodeAvailable_) {
            QSKIP("Node.js with built-in WebSocket unavailable");
        }
        je::MainWindow window;
        auto* editor = window.openFile(source_);
        auto* debug = actionNamed(window, "Debug Current File");
        auto* session = window.findChild<je::DebugSession*>();
        QVERIFY(editor && debug && session);
        QTRY_VERIFY_WITH_TIMEOUT(editor->toPlainText().contains("node-result"), kTimeoutMs);
        editor->setTextCursor(QTextCursor(editor->document()->findBlockByNumber(kBreakLine)));
        editor->toggleBreakpoint();
        QSignalSpy reached(session, &je::DebugSession::locationReached);
        QSignalSpy finished(session, &je::DebugSession::finished);
        QString output;
        connect(session, &je::DebugSession::output, this, [&](const QString& text) { output += text; });
        debug->trigger();
        QVERIFY2(session->isActive(), qPrintable(window.statusBar()->currentMessage()));
        QTRY_VERIFY_WITH_TIMEOUT(!reached.isEmpty() || !finished.isEmpty(), kTimeoutMs);
        QVERIFY2(!reached.isEmpty(), qPrintable(output + session->errorOutput()));
        QCOMPARE(je::pathKey(reached.first().at(0).toString()), je::pathKey(source_));
        QCOMPARE(reached.first().at(1).toInt(), kBreakLine);
        QVERIFY(session->isPaused());
        QString watched;
        session->evaluateWatch("box.amount", this, [&](bool, const QString& value) { watched = value; });
        QTRY_COMPARE_WITH_TIMEOUT(watched, "5", kTimeoutMs);
        session->stepOver();
        QTRY_COMPARE_WITH_TIMEOUT(reached.size(), 2, kTimeoutMs);
        QCOMPARE(reached.last().at(1).toInt(), kBreakLine + 1);
        session->resume();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QVERIFY2(output.contains("node-result 6"), qPrintable(output));
        QVERIFY(!output.contains("ws://"));
    }

    void connectToChromeRequiresAnExplicitLocalPage() {
        je::MainWindow window;
        QVERIFY(window.openFile(source_));
        auto* attach = actionNamed(window, "Connect to Chrome…");
        QVERIFY(attach);
        attach->trigger();
        auto* dialog = window.findChild<QDialog*>("chromeConnect");
        QVERIFY(dialog && !dialog->isModal());
        auto* url = dialog->findChild<QLineEdit*>();
        auto* ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        QVERIFY(url && ok && !ok->isEnabled());
        for (const auto* invalid : {"ws://example.invalid:9222/devtools/page/ABC",
                                    "ws://127.0.0.1.example.invalid:9222/devtools/page/ABC",
                                    "ws://127.0.0.1:9222/devtools/browser/ABC",
                                    "ws://127.0.0.1:65536/devtools/page/ABC",
                                    "ws://127.0.0.1:9222/devtools/page/ABC?query",
                                    "ws://user@127.0.0.1:9222/devtools/page/ABC"}) {
            url->setText(QString::fromLatin1(invalid));
            QVERIFY(!ok->isEnabled());
        }
        url->setText(QStringLiteral("ws://127.0.0.1:9222/devtools/page/ABC"));
        QVERIFY(ok->isEnabled());
        dialog->reject();
        QVERIFY(!window.findChild<je::DebugSession*>()->isActive());
    }

    void chromeConnection_data() {
        QTest::addColumn<bool>("remote");
        QTest::newRow("debug local page and leave it running") << false;
        QTest::newRow("decline remote page before enabling the debugger") << true;
    }

    void chromeConnection() {
        QFETCH(bool, remote);
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!nodeAvailable_ || !QFile::exists(python)) {
            QSKIP("Needs Node.js with WebSocket and a test Python for the local page fixture");
        }
        QProcess fixture;
        fixture.setWorkingDirectory(project_.path());
        fixture.start(python, {"-I", "-u", QStringLiteral(JEDITOR_CHROME_FIXTURE), remote ? "remote" : "local"});
        QTRY_VERIFY_WITH_TIMEOUT(fixture.canReadLine(), kTimeoutMs);
        const auto endpoint = QString::fromUtf8(fixture.readLine()).trimmed();
        QVERIFY(endpoint.startsWith("ws://127.0.0.1:"));
        je::MainWindow window;
        auto* editor = window.openFile(source_);
        QVERIFY(editor);
        QTRY_VERIFY_WITH_TIMEOUT(editor->toPlainText().contains("node-result"), kTimeoutMs);
        editor->setTextCursor(QTextCursor(editor->document()->findBlockByNumber(kBreakLine)));
        editor->toggleBreakpoint();
        auto* session = window.findChild<je::DebugSession*>();
        QSignalSpy reached(session, &je::DebugSession::locationReached);
        QSignalSpy scopes(session, &je::DebugSession::scopesChanged);
        QSignalSpy finished(session, &je::DebugSession::finished);
        QSignalSpy sent(session->findChild<je::DapClient*>(), &je::DapClient::messageSent);
        QString output;
        connect(session, &je::DebugSession::output, this, [&](const QString& text) { output += text; });
        actionNamed(window, "Connect to Chrome…")->trigger();
        auto* dialog = window.findChild<QDialog*>("chromeConnect");
        dialog->findChild<QLineEdit*>()->setText(endpoint);
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QTRY_VERIFY_WITH_TIMEOUT(!scopes.isEmpty() || !finished.isEmpty(), kTimeoutMs);
        if (!remote) {
            QVERIFY2(!reached.isEmpty(), qPrintable(output));
            QCOMPARE(je::pathKey(reached.first().at(0).toString()), je::pathKey(source_));
            checkChromePause(session, reached, scopes);
        }
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(finished.first().first().toBool(), remote);
        QCOMPARE(reached.isEmpty(), remote);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.state(), QProcess::NotRunning, kTimeoutMs);
        QVERIFY2(fixture.exitCode() == 0, fixture.readAllStandardError().constData());
        QVERIFY(!output.contains(endpoint));
        for (const auto& packet : sent) {
            QVERIFY(!QJsonDocument(packet.first().toJsonObject()).toJson().contains(endpoint.toUtf8()));
        }
    }

    void nodeCanStepIntoAndOutOfTheFirstCall() {
        if (!nodeAvailable_) {
            QSKIP("No Node.js WebSocket");
        }
        constexpr int kCallLine = 6;
        je::BreakpointStore breakpoints;
        breakpoints.toggle(source_, kCallLine);
        je::DebugSession session(&breakpoints);
        QSignalSpy reached(&session, &je::DebugSession::locationReached);
        QSignalSpy done(&session, &je::DebugSession::finished);
        QVERIFY(session.start(nodeLaunch(source_)));
        QTRY_VERIFY_WITH_TIMEOUT(!reached.isEmpty() || !done.isEmpty(), kTimeoutMs);
        QVERIFY(!reached.isEmpty());
        QCOMPARE(reached.last().at(1).toInt(), kCallLine);
        session.stepInto();
        QTRY_COMPARE_WITH_TIMEOUT(reached.size(), 2, kTimeoutMs);
        QCOMPARE(session.frames().first().name, "add");
        session.stepOut();
        QTRY_COMPARE_WITH_TIMEOUT(reached.size(), 3, kTimeoutMs);
        QCOMPARE(session.frames().size(), 1);
        session.stop();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
    }

    void nodeReadsAndUpdatesObjectMembers() {
        if (!nodeAvailable_) {
            QSKIP("No Node.js WebSocket");
        }
        je::BreakpointStore breakpoints;
        breakpoints.toggle(source_, kBreakLine);
        je::DebugSession session(&breakpoints);
        QSignalSpy scopes(&session, &je::DebugSession::scopesChanged);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QString output;
        connect(&session, &je::DebugSession::output, this, [&](const QString& text) { output += text; });
        auto launch = nodeLaunch(source_);
        launch.arguments = {"--literal", "snow 雪"};
        QVERIFY(session.start(launch));
        QTRY_VERIFY_WITH_TIMEOUT(!scopes.isEmpty(), kTimeoutMs);
        const auto frame = scopes.first().first().value<QList<je::DebugVariable>>();
        QVERIFY(!frame.isEmpty());
        const auto locals = variables(&session, frame.first().reference);
        const auto box = std::find_if(locals.cbegin(), locals.cend(), [](const auto& item) { return item.name == "box"; });
        QVERIFY(box != locals.cend());
        const auto members = variables(&session, box->reference);
        QCOMPARE(members.size(), 1);
        QCOMPARE(members.first().name, "amount");
        QCOMPARE(members.first().value, "5");
        QString assignment;
        session.setVariable(box->reference, "amount", "20 + 10", this,
                            [&](bool, const QString& reply) { assignment = reply; });
        QTRY_COMPARE_WITH_TIMEOUT(assignment, "30", kTimeoutMs);
        QString answer;
        session.evaluate("process.argv[3] + ' ' + box.amount", this, [&](bool, const QString& reply) { answer = reply; });
        QTRY_COMPARE_WITH_TIMEOUT(answer, "\"snow 雪 30\"", kTimeoutMs);
        session.resume();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QVERIFY2(output.contains("node-result 31"), qPrintable(output));
    }

    void nodeConditionsHitCountsAndLogpoints() {
        if (!nodeAvailable_) {
            QSKIP("No Node.js WebSocket");
        }
        const auto loop = project_.filePath("loop.cjs");
        QVERIFY(saveScript(loop, "let sum = 0;\nfor (let i = 0; i < 4; ++i) {\n    sum += i;\n}\nconsole.log(sum);\n"));
        je::BreakpointStore breakpoints;
        breakpoints.setLines(loop, {2, 4});
        breakpoints.setOptions(loop, 2, {"i >= 1", "2", ""});
        breakpoints.setOptions(loop, 4, {"", "", "summary {sum}"});
        je::DebugSession session(&breakpoints);
        QSignalSpy reached(&session, &je::DebugSession::locationReached);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QString output;
        connect(&session, &je::DebugSession::output, this, [&](const QString& text) { output += text; });
        QVERIFY(session.start(nodeLaunch(loop)));
        QTRY_VERIFY_WITH_TIMEOUT(!reached.isEmpty() || !finished.isEmpty(), kTimeoutMs);
        QCOMPARE(reached.size(), 1);
        QCOMPARE(reached.first().at(1).toInt(), 2);
        QString watched;
        session.evaluateWatch("i", this, [&](bool, const QString& reply) { watched = reply; });
        QTRY_COMPARE_WITH_TIMEOUT(watched, "2", kTimeoutMs);
        session.resume();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(reached.size(), 1);
        QVERIFY2(output.contains("summary 6"), qPrintable(output));
    }

    // Node 只偶爾在結束時多印一次連線位址，所以由程式自己印出同樣的幾行 / Node prints the address again only now and then
    // as it ends, so the program prints the same lines itself.
    void nodeDebuggerMessagesStayOutOfTheOutput() {
        if (!nodeAvailable_) {
            QSKIP("No Node.js WebSocket");
        }
        const auto path = project_.filePath("messages.cjs");
        QVERIFY(saveScript(path, "console.error('Debugger ending on ws://127.0.0.1:9229/0f2c936f-b1cd-4ac9-aab3-f63b0f33d55e');\n"
                                 "console.error('For help, see: https://nodejs.org/en/docs/inspector');\n"
                                 "console.error('own error, see ws://example.invalid');\n"));
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QString output;
        connect(&session, &je::DebugSession::output, this, [&](const QString& text) { output += text; });
        QVERIFY(session.start(nodeLaunch(path)));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QVERIFY2(output.contains("own error, see ws://example.invalid"), qPrintable(output));
        QVERIFY2(!output.contains("127.0.0.1") && !output.contains("For help, see"), qPrintable(output));
    }

    void jumpToJavaScriptClassOpensItsConstructor() {
        if (!nodeAvailable_) {
            QSKIP("No Node.js WebSocket");
        }
        const auto path = project_.filePath("class.mjs");
        QVERIFY(saveScript(path, "class Box {\n  constructor(v) { this.v = v; }\n}\n"
                                 "const box = new Box(7);\nconsole.log(box.v);\n"));
        je::BreakpointStore breakpoints;
        breakpoints.toggle(path, 4);
        je::DebugSession session(&breakpoints);
        je::DebugPanel panel(&session);
        auto* tree = panel.findChild<QTabWidget*>()->currentWidget()->findChild<QTreeWidget*>();
        QSignalSpy jumped(&panel, &je::DebugPanel::locationActivated);
        QSignalSpy missing(&panel, &je::DebugPanel::message);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        panel.show();
        QVERIFY(session.start(nodeLaunch(path)));
        const auto box = [tree] { return tree->findItems("box", Qt::MatchRecursive | Qt::MatchExactly).value(0); };
        QTRY_VERIFY_WITH_TIMEOUT(box(), kTimeoutMs);
        tree->setFocus();
        tree->setCurrentItem(box());
        QTest::keyClick(tree, Qt::Key_F4, Qt::ShiftModifier);
        QTRY_VERIFY_WITH_TIMEOUT(!jumped.isEmpty() || !missing.isEmpty(), kTimeoutMs);
        QCOMPARE(jumped.size(), 1);
        QCOMPARE(je::pathKey(jumped.first().at(0).toString()), je::pathKey(path));
        QCOMPARE(jumped.first().at(1).toInt(), 1);
        session.stop();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
    }

    void nodePagesIndexedValuesWithoutReadingGetters() {
        if (!nodeAvailable_) {
            QSKIP("No Node.js WebSocket");
        }
        const auto path = project_.filePath("array.mjs");
        QVERIFY(saveScript(path, "let reads = 0;\nconst values = Array.from({length: 1200}, (_, i) => i);\n"
                                 "Object.defineProperty(values, 2, {get() { reads++; return 42; }});\n"
                                 "console.log(reads);\n"));
        je::BreakpointStore breakpoints;
        breakpoints.toggle(path, 3);
        je::DebugSession session(&breakpoints);
        QSignalSpy scopes(&session, &je::DebugSession::scopesChanged);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QVERIFY(session.start(nodeLaunch(path)));
        QTRY_VERIFY_WITH_TIMEOUT(!scopes.isEmpty(), kTimeoutMs);
        const auto frame = scopes.first().first().value<QList<je::DebugVariable>>();
        QVERIFY(!frame.isEmpty());
        const auto locals = variables(&session, frame.first().reference);
        const auto values = std::find_if(locals.cbegin(), locals.cend(), [](const auto& value) { return value.name == "values"; });
        QVERIFY(values != locals.cend());
        const auto first = variables(&session, values->reference);
        QVERIFY(first.size() > 3 && first.size() < 1200 && first[2].readOnly);
        const auto length = std::find_if(first.cbegin(), first.cend(), [](const auto& item) { return item.name == "length"; });
        QVERIFY(length != first.cend() && length->value == "1200");
        const auto next = variables(&session, first.last().reference);
        QVERIFY(!next.isEmpty());
        QCOMPARE(next.first().name, "200");
        QString watched;
        session.evaluateWatch("reads", this, [&](bool, const QString& reply) { watched = reply; });
        QTRY_COMPARE_WITH_TIMEOUT(watched, "0", kTimeoutMs);
        session.stop();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
    }

    void stoppingNodeDoesNotLeaveTheLaunchedScriptRunning_data() {
        QTest::addColumn<QString>("action");
        QTest::newRow("stop") << QStringLiteral("stop");
        QTest::newRow("close debugger") << QStringLiteral("close");
        QTest::newRow("exit the application") << QStringLiteral("exit");
    }

    void stoppingNodeDoesNotLeaveTheLaunchedScriptRunning() {
        QFETCH(QString, action);
        if (!nodeAvailable_) {
            QSKIP("No Node.js WebSocket");
        }
        QTemporaryDir dir;
        const auto script = dir.filePath("stop.js");
        QVERIFY(saveScript(script, "const fs = require('node:fs');\n"
                                   "console.log('ready');\n"
                                   "const check = setInterval(() => {\n"
                                   "  if (fs.existsSync('gate')) { fs.writeFileSync('leaked', '1'); clearInterval(check); }\n"
                                   "}, 10);\nsetTimeout(() => clearInterval(check), 3000);\n"));
        je::BreakpointStore breakpoints;
        auto session = std::make_unique<je::DebugSession>(&breakpoints);
        QSignalSpy finished(session.get(), &je::DebugSession::finished);
        QString output;
        connect(session.get(), &je::DebugSession::output, this, [&](const QString& text) { output += text; });
        auto launch = nodeLaunch(script);
        launch.workingDirectory = dir.path();
        if (action == "exit") {
            QProcess application;
            application.start(QCoreApplication::applicationFilePath(), {"--close-running-node", script});
            QVERIFY(application.waitForFinished(kTimeoutMs));
            QCOMPARE(application.exitCode(), 0);
        } else {
            QVERIFY(session->start(launch));
            QTRY_VERIFY_WITH_TIMEOUT(output.contains("ready"), kTimeoutMs);
            if (action == "close") {
                session.reset();
                QTest::qWait(250);
            } else {
                session->stop();
                QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
            }
        }
        QVERIFY(saveScript(dir.filePath("gate"), "1"));
        QVERIFY(!QTest::qWaitFor([&] { return QFile::exists(dir.filePath("leaked")); }, 300));
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (app.arguments().value(1) == "--close-running-node") {
        return closeWhileRunning(app, app.arguments().value(2));
    }
    TestJavaScriptDebug tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "test_javascript_debug.moc"
