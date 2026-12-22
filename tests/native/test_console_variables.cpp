// Python Console 的變數窗格：協定解析、上限、懶載入的樹，以及真正直譯器裡每個敘述後的摘要。
// The Python Console's variables pane: protocol parsing, limits, the lazy tree, and snapshots after each
// statement in a real interpreter.

#include "core/ConsoleVariables.h"
#include "ui/ConsoleVariablesPanel.h"
#include "ui/PythonConsolePage.h"
#include "ui/TerminalWidget.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

#include <memory>

namespace {

constexpr int kTimeoutMs = 30000;
constexpr qsizetype kMaxTextChars = 1000;

QJsonObject variable(const QString& name, const QString& type, const QString& value, bool expandable = false) {
    return {{"name", name}, {"type", type}, {"value", value}, {"expandable", expandable}};
}

QByteArray snapshotJson(const QJsonArray& variables, qint64 sequence = 1, int protocol = 1) {
    const QJsonObject object{{"protocol", protocol}, {"seq", sequence}, {"shell", "python"}, {"variables", variables}, {"truncated", false}};
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QByteArray childrenJson(qint64 id, const QJsonArray& path, const QJsonArray& children, const QString& error = {}) {
    QJsonObject object{{"protocol", 1}, {"id", id}, {"path", path}, {"children", children}, {"truncated", false}};
    if (!error.isEmpty()) {
        object.insert("error", error);
    }
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

bool writeFile(const QString& path, const QByteArray& data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

const je::ConsoleVariable* findVariable(const QList<je::ConsoleVariable>& variables, const QString& name) {
    for (const je::ConsoleVariable& entry : variables) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

QString testPython() {
    const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
    return QFileInfo(python).isFile() ? python : QString();
}

bool hasModule(const QString& python, const QString& module) {
    QProcess process;
    process.start(python, {QStringLiteral("-c"), QStringLiteral("import ") + module});
    return process.waitForFinished(kTimeoutMs) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

/// 經由管線跑橋接的直譯器（不經過虛擬終端機），通道與編輯器用的完全一樣。
/// An interpreter running the bridge over pipes (no pseudo-terminal), with exactly the editor's channel.
class BridgeProcess {
public:
    bool start(const QString& python, bool useIPython) {
        const QString bridge = channel_.filePath(QLatin1String(je::console_channel::kBridgeFile));
        if (!channel_.isValid() || !writeFile(bridge, je::consoleBridgeScript())
            || !writeFile(channel_.filePath(QLatin1String(je::console_channel::kEnabledFile)), {})) {
            return false;
        }
        const QStringList command = je::consoleCommand(python, QDir::toNativeSeparators(bridge));
        process_.setProcessEnvironment(
            je::consoleEnvironment(QProcessEnvironment::systemEnvironment(), QDir::toNativeSeparators(channel_.path()), useIPython));
        process_.setWorkingDirectory(QDir::tempPath());
        process_.setProcessChannelMode(QProcess::MergedChannels);
        process_.start(command.first(), command.mid(1));
        return process_.waitForStarted(kTimeoutMs);
    }

    ~BridgeProcess() {
        process_.closeWriteChannel();
        if (!process_.waitForFinished(kTimeoutMs)) {
            process_.kill();
            process_.waitForFinished(kTimeoutMs);
        }
    }

    void send(const QByteArray& code) { process_.write(code); }

    bool request(qint64 id, const je::ConsoleVariablePath& path) {
        return writeFile(channel_.filePath(je::consoleRequestFileName(id)), je::consoleChildrenRequest(id, path));
    }

    /// 讀一輪通道；回傳目前最新的摘要裡有沒有 name / Read the channel once; whether the newest snapshot has name.
    bool poll(const QString& name = {}) {
        je::ConsoleChannelUpdate update = je::readConsoleChannel(channel_.path(), last_);
        if (update.snapshot) {
            last_ = update.snapshot->sequence;
            snapshot = std::move(update.snapshot);
        }
        answers.append(update.children);
        output += process_.readAll();
        return snapshot && (name.isEmpty() || findVariable(snapshot->variables, name) != nullptr);
    }

    const je::ConsoleChildren* answer(qint64 id) {
        poll();
        for (const je::ConsoleChildren& children : std::as_const(answers)) {
            if (children.id == id) {
                return &children;
            }
        }
        return nullptr;
    }

    std::optional<je::ConsoleSnapshot> snapshot;
    QList<je::ConsoleChildren> answers;
    QByteArray output;

private:
    QTemporaryDir channel_;
    QProcess process_;
    qint64 last_ = 0;
};

}  // namespace

class TestConsoleVariables : public QObject {
    Q_OBJECT

private slots:
    void snapshotsAreParsed() {
        QJsonObject list = variable("items", "list", "[1, 2]", true);
        list.insert("count", 2);
        const auto snapshot = je::parseConsoleSnapshot(snapshotJson({variable("x", "int", "41"), list}, 7));
        QVERIFY(snapshot.has_value());
        QCOMPARE(snapshot->sequence, 7);
        QCOMPARE(snapshot->shell, QString("python"));
        QCOMPARE(snapshot->variables.size(), 2);
        QCOMPARE(snapshot->variables.at(0).count, -1);
        QCOMPARE(snapshot->variables.at(1).count, 2);
        QVERIFY(snapshot->variables.at(1).expandable);
    }

    void malformedSnapshotsAreRejected() {
        QVERIFY(!je::parseConsoleSnapshot("x = 1").has_value());
        QVERIFY(!je::parseConsoleSnapshot(snapshotJson({}, 1, 2)).has_value());
        QVERIFY(!je::parseConsoleSnapshot(snapshotJson({}, -1)).has_value());
        QVERIFY(!je::parseConsoleSnapshot(snapshotJson({QJsonObject{{"name", "x"}}})).has_value());
        QJsonArray tooMany;
        for (int index = 0; index <= 1000; ++index) {
            tooMany.append(variable(QString("v%1").arg(index), "int", "1"));
        }
        QVERIFY(!je::parseConsoleSnapshot(snapshotJson(tooMany)).has_value());
    }

    void longTextIsClipped() {
        QJsonObject entry = variable(QString(5000, u'n'), "str", QString(5000, u'v'));
        entry.insert("count", -42);
        const auto snapshot = je::parseConsoleSnapshot(snapshotJson({entry}));
        QVERIFY(snapshot.has_value());
        QCOMPARE(snapshot->variables.first().name.size(), kMaxTextChars);
        QCOMPARE(snapshot->variables.first().value.size(), kMaxTextChars);
        QCOMPARE(snapshot->variables.first().count, -1);
    }

    void childrenAnswersAreParsed() {
        const auto children = je::parseConsoleChildren(childrenJson(4, {"data", 0, 2}, {variable("0", "int", "10")}));
        QVERIFY(children.has_value());
        QCOMPARE(children->id, 4);
        QCOMPARE(children->path, (je::ConsoleVariablePath{"data", {0, 2}}));
        QCOMPARE(children->children.size(), 1);
        const auto failed = je::parseConsoleChildren(childrenJson(5, {"gone"}, {}, "KeyError: 'gone'"));
        QVERIFY(failed.has_value());
        QCOMPARE(failed->error, QString("KeyError: 'gone'"));
        QVERIFY(!je::parseConsoleChildren(childrenJson(6, {}, {})).has_value());
        QVERIFY(!je::parseConsoleChildren(childrenJson(6, {"data", -1}, {})).has_value());
        QVERIFY(!je::parseConsoleChildren(childrenJson(6, {"data", 1.5}, {})).has_value());
        QVERIFY(!je::parseConsoleChildren(childrenJson(6, {0}, {})).has_value());
    }

    void requestsNameTheirPath() {
        const QJsonObject request = QJsonDocument::fromJson(je::consoleChildrenRequest(3, {"data", {1, 4}})).object();
        QCOMPARE(request.value("id").toInteger(), 3);
        QCOMPARE(request.value("path").toArray(), (QJsonArray{"data", 1, 4}));
        const QJsonObject refresh = QJsonDocument::fromJson(je::consoleChildrenRequest(9, {})).object();
        QVERIFY(refresh.value("path").toArray().isEmpty());
        QCOMPARE(je::consoleRequestFileName(12), QString("request-12.json"));
    }

    void theChannelYieldsTheNewestSnapshotAndDeletesWhatItRead() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QVERIFY(writeFile(folder.filePath("snapshot-1.json"), snapshotJson({variable("old", "int", "1")}, 1)));
        QVERIFY(writeFile(folder.filePath("snapshot-3.json"), snapshotJson({variable("new", "int", "3")}, 3)));
        QVERIFY(writeFile(folder.filePath("children-2.json"), childrenJson(2, {"new"}, {})));
        QVERIFY(writeFile(folder.filePath(".snapshot-4.json.tmp"), "{"));
        QVERIFY(writeFile(folder.filePath("snapshot-x.json"), "{}"));
        const je::ConsoleChannelUpdate update = je::readConsoleChannel(folder.path(), 0);
        QVERIFY(update.snapshot.has_value());
        QCOMPARE(update.snapshot->variables.first().name, QString("new"));
        QCOMPARE(update.children.size(), 1);
        QCOMPARE(QDir(folder.path()).entryList(QDir::Files | QDir::Hidden, QDir::Name),
                 (QStringList{".snapshot-4.json.tmp", "snapshot-x.json"}));
        QVERIFY(writeFile(folder.filePath("snapshot-3.json"), snapshotJson({}, 3)));
        QVERIFY(!je::readConsoleChannel(folder.path(), 3).snapshot.has_value());
    }

    void theCommandKeepsPythonsOwnRepl() {
        const QStringList command = je::consoleCommand("python", "C:/tmp/bridge.py");
        QCOMPARE(command.mid(0, 3), (QStringList{"python", "-i", "-c"}));
        QVERIFY(command.at(3).contains("run_path"));
        QCOMPARE(command.last(), QString("C:/tmp/bridge.py"));
        const QProcessEnvironment environment = je::consoleEnvironment({}, "C:/tmp/channel", true);
        QCOMPARE(environment.value(je::console_channel::kChannelEnv), QString("C:/tmp/channel"));
        QCOMPARE(environment.value(je::console_channel::kIPythonEnv), QString("1"));
        QVERIFY(je::consoleBridgeScript().contains("PROTOCOL = 1"));
    }

    void thePanelFetchesChildrenOnlyWhenExpanded() {
        je::ConsoleVariablesPanel panel;
        QList<je::ConsoleVariablePath> requested;
        panel.setRequester([&requested](const je::ConsoleVariablePath& path) {
            requested.append(path);
            return static_cast<qint64>(requested.size());
        });
        QTreeWidget* tree = panel.tree();
        panel.showSnapshot(*je::parseConsoleSnapshot(snapshotJson({variable("data", "dict", "{...}", true), variable("x", "int", "1")})));
        QCOMPARE(tree->topLevelItemCount(), 2);
        QVERIFY(requested.isEmpty());
        tree->topLevelItem(0)->setExpanded(true);
        QCOMPARE(requested, (QList<je::ConsoleVariablePath>{{"data", {}}}));
        panel.showChildren(*je::parseConsoleChildren(childrenJson(1, {"data"}, {variable("'a'", "list", "[1]", true)})));
        QTreeWidgetItem* child = tree->topLevelItem(0)->child(0);
        QCOMPARE(child->text(0), QString("'a'"));
        child->setExpanded(true);
        QCOMPARE(requested.last(), (je::ConsoleVariablePath{"data", {0}}));
        // 新的摘要讓舊回覆作廢，展開過的列自己再要一次 / A new snapshot makes old answers stale; rows that were
        // expanded ask again by themselves.
        panel.showSnapshot(*je::parseConsoleSnapshot(snapshotJson({variable("data", "dict", "{...}", true)}, 2)));
        QCOMPARE(requested.size(), 3);
        QCOMPARE(requested.last(), (je::ConsoleVariablePath{"data", {}}));
        panel.showChildren(*je::parseConsoleChildren(childrenJson(2, {"data", 0}, {variable("0", "int", "1")})));
        QCOMPARE(tree->topLevelItem(0)->child(0)->text(0), QString("Loading…"));
        panel.showChildren(*je::parseConsoleChildren(childrenJson(3, {"data"}, {}, "KeyError: 'data'")));
        QCOMPARE(tree->topLevelItem(0)->child(0)->text(0), QString("KeyError: 'data'"));
    }

    void setRequestsCarryALiteralAndOnlyFailuresAnswer() {
        const QJsonObject request = QJsonDocument::fromJson(je::consoleSetRequest(4, {"items", {2}}, "[1, 2]")).object();
        QCOMPARE(request.value("kind").toString(), QString("set"));
        QCOMPARE(request.value("value").toString(), QString("[1, 2]"));
        QCOMPARE(request.value("path").toArray(), (QJsonArray{"items", 2}));
        QCOMPARE(QJsonDocument::fromJson(je::consoleSetRequest(5, {"x", {}}, QString(5000, u'1'))).object().value("value").toString().size(),
                 je::kMaxConsoleValueChars);

        je::ConsoleVariablesPanel panel;
        QList<QPair<je::ConsoleVariablePath, QString>> sets;
        panel.setRequester([](const je::ConsoleVariablePath&) { return qint64{1}; });
        panel.setSetter([&sets](const je::ConsoleVariablePath& path, const QString& value) {
            sets.append({path, value});
            return static_cast<qint64>(100 + sets.size());
        });
        QSignalSpy rejected(&panel, &je::ConsoleVariablesPanel::valueRejected);
        QTreeWidget* tree = panel.tree();
        panel.showSnapshot(*je::parseConsoleSnapshot(snapshotJson(
            {variable("items", "list", "[1, 2]", true), variable("obj", "Thing", "<Thing>", true)})));
        tree->topLevelItem(0)->setExpanded(true);
        tree->topLevelItem(1)->setExpanded(true);
        panel.showChildren(*je::parseConsoleChildren(childrenJson(1, {"items"}, {variable("0", "int", "1"), variable("1", "int", "2")})));
        QTreeWidgetItem* item = tree->topLevelItem(0)->child(1);
        QVERIFY(je::ConsoleVariablesPanel::canSetValue(tree->topLevelItem(0)));
        QVERIFY(je::ConsoleVariablesPanel::canSetValue(item));
        // 自訂物件的屬性不能設 / Attributes of a custom object cannot be set.
        QVERIFY(!je::ConsoleVariablesPanel::canSetValue(tree->topLevelItem(1)->child(0)));
        QVERIFY(!panel.setValue(item, "  "));
        QVERIFY(panel.setValue(item, " 'two' "));
        QCOMPARE(sets.size(), 1);
        QCOMPARE(sets.first().first, (je::ConsoleVariablePath{"items", {1}}));
        QCOMPARE(sets.first().second, QString("'two'"));
        // 失敗的回覆只報錯，不動樹 / A failure only reports; the tree stays as it was.
        panel.showChildren(*je::parseConsoleChildren(childrenJson(101, {"items", 1}, {}, "ValueError: malformed node")));
        QCOMPARE(rejected.size(), 1);
        QCOMPARE(rejected.first().first().toString(), QString("ValueError: malformed node"));
        QCOMPARE(tree->topLevelItem(0)->child(1)->text(2), QString("2"));
    }

    void theBridgeReportsGlobalsAfterEachStatement() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        BridgeProcess console;
        QVERIFY(console.start(python, false));
        console.send("x = 41\nprint('snapshot-99.json')\nbig = list(range(500))\ndata = {'a': [1, 2, 3], 'text': 'y' * 5000}\n");
        console.send("class Slow:\n    def __repr__(self):\n        while True:\n            pass\n\ns = Slow()\ns.inner = 7\ndone = True\n");
        QTRY_VERIFY_WITH_TIMEOUT(console.poll("done"), kTimeoutMs);
        QStringList names;
        for (const je::ConsoleVariable& entry : console.snapshot->variables) {
            names.append(entry.name);
        }
        // 橋接沒有在 __main__ 留下任何名稱 / The bridge left no name behind in __main__.
        QCOMPARE(names, (QStringList{"Slow", "big", "data", "done", "s", "x"}));
        QCOMPARE(findVariable(console.snapshot->variables, "x")->value, QString("41"));
        QCOMPARE(findVariable(console.snapshot->variables, "big")->count, 500);
        QCOMPARE(findVariable(console.snapshot->variables, "s")->value, QString("<timed out>"));
        QVERIFY(findVariable(console.snapshot->variables, "s")->expandable);
        QVERIFY(console.request(1, {"data", {}}) && console.request(2, {"big", {}}) && console.request(3, {"data", {0}}));
        QTRY_VERIFY_WITH_TIMEOUT(console.answer(1) && console.answer(2) && console.answer(3), kTimeoutMs);
        const je::ConsoleChildren* data = console.answer(1);
        QCOMPARE(data->children.size(), 2);
        QCOMPARE(data->children.at(0).name, QString("'a'"));
        QVERIFY(data->children.at(1).value.size() <= 200);
        QCOMPARE(console.answer(2)->children.size(), 100);
        QVERIFY(console.answer(2)->truncated);
        QCOMPARE(console.answer(3)->children.size(), 3);
        QVERIFY(console.request(4, {"s", {}}));
        QTRY_VERIFY_WITH_TIMEOUT(console.answer(4) != nullptr, kTimeoutMs);
        QCOMPARE(console.answer(4)->children.first().name, QString("inner"));
    }

    void ipythonIsUsedWhenInstalled() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        const bool installed = hasModule(python, "IPython");
        BridgeProcess console;
        QVERIFY(console.start(python, true));
        console.send("y = 2\n");
        QTRY_VERIFY_WITH_TIMEOUT(console.poll("y"), kTimeoutMs);
        // 沒有 IPython 時照常用標準主控台 / Without IPython the standard console is used as usual.
        QCOMPARE(console.snapshot->shell, installed ? QString("ipython") : QString("python"));
        QCOMPARE(console.snapshot->variables.size(), 1);
        console.send("exit()\n");
        if (!installed) {
            QSKIP("IPython is not installed in the test interpreter; the fallback was checked");
        }
    }

    void theConsolePageShowsVariablesFromTheTerminal() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::PythonConsolePage page;
        page.setVariablesShown(true);
        page.resize(800, 400);
        page.show();
        page.start(python, QDir::tempPath(), QProcessEnvironment::systemEnvironment());
        QVERIFY(!page.channelFolder().isEmpty());
        page.terminal()->sendText("zz = 5\r");
        const auto shows = [&page](const QString& name) {
            const QList<QTreeWidgetItem*> found = page.variables()->tree()->findItems(name, Qt::MatchExactly);
            return !found.isEmpty();
        };
        QTRY_VERIFY_WITH_TIMEOUT(shows("zz"), kTimeoutMs);
        page.setVariablesShown(false);
        QCOMPARE(page.variables()->tree()->topLevelItemCount(), 0);
        QVERIFY(!QFileInfo::exists(QDir(page.channelFolder()).filePath(je::console_channel::kEnabledFile)));
        page.setVariablesShown(true);
        QTRY_VERIFY_WITH_TIMEOUT(shows("zz"), kTimeoutMs);
    }
};

QTEST_MAIN(TestConsoleVariables)
#include "test_console_variables.moc"
