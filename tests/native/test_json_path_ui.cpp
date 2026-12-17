#include "core/BackgroundTasks.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/JsonPathPanel.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QClipboard>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QSemaphore>
#include <QTableView>
#include <QTabWidget>
#include <QThreadPool>
#include <QToolButton>
#include <QtConcurrentRun>
#include <QtTest>

#include <memory>

namespace {

struct Controls {
    explicit Controls(je::JsonPathPanel* panel)
        : query(panel->findChild<QLineEdit*>("jsonPathQuery")), table(panel->findChild<QTableView*>("jsonPathResults")),
          run(panel->findChild<QPushButton*>("jsonPathRun")), stop(panel->findChild<QPushButton*>("jsonPathStop")),
          path(panel->findChild<QPushButton*>("jsonPathCopyPath")), value(panel->findChild<QPushButton*>("jsonPathCopyValue")),
          error(panel->findChild<QPushButton*>("jsonPathError")), status(panel->findChild<QLabel*>("jsonPathStatus")) {}

    bool valid() const { return query && table && table->model() && run && stop && path && value && status && error; }
    void submit(const QString& expression) const {
        query->setText(expression);
        QTest::keyClick(query, Qt::Key_Return);
    }
    int count() const { return table->model()->rowCount(); }
    QString cell(int row, int column) const { return table->model()->index(row, column).data().toString(); }

    QLineEdit* query;
    QTableView* table;
    QPushButton* run;
    QPushButton* stop;
    QPushButton* path;
    QPushButton* value;
    QPushButton* error;
    QLabel* status;
};

// 固定排程順序，測試不靠特定機器上的解析耗時。
// Make the order deterministic without depending on a particular machine's parsing speed.
struct PausedWorker {
    PausedWorker() {
        pool->setMaxThreadCount(1);
        worker = QtConcurrent::run(pool, [this] {
            started.release();
            resume.tryAcquire(1, 15000);
        });
    }
    ~PausedWorker() {
        resume.release();
        worker.waitForFinished();
        pool->setMaxThreadCount(original);
    }
    QThreadPool* pool = QThreadPool::globalInstance();
    int original = pool->maxThreadCount();
    QSemaphore started;
    QSemaphore resume;
    QFuture<void> worker;
};

QString document(const QTemporaryDir& project, const QString& name, const QByteArray& content) {
    QFile file(project.filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) {
        return {};
    }
    return file.fileName();
}

QAction* toolToggle(je::MainWindow& window) {
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->shortcuts().contains(QKeySequence("Alt+Shift+Return"))) {
            return action;
        }
    }
    return nullptr;
}

}  // namespace

class TestJsonPathUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void navigatesAndCopiesExactSpansFromTheUnsavedDocument();
    void distinguishesBadQueriesBadJsonAndNoMatches();
    void cancellingAQueuedJobNeverBlocksEditing();
    void destroyingTheDocumentAndPanelRetiresWork();
    void splitAndSaveAsUseThePrimaryDocumentsLanguage();
    void copyingALargeValueIsCancellableAndNeverCopiesAStaleResult();
    void examplesPrepareTheQueryAndKeyboardFocusMovesToResults();
    void largeScanReturnsToTheEventLoopBeforePublishing();
    void mainWindowLazilyKeepsOnePanelWhenLifted();
    void switchingAwayAndBackDiscardsPendingResults();

private:
    QTemporaryDir config_;
};

void TestJsonPathUi::initTestCase() {
    QVERIFY(config_.isValid());
    qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    auto settings = je::openSettings();
    for (const auto* language : {"json", "jsonc"}) {
        settings->setValue(QStringLiteral("lsp/") + language, config_.filePath("missing-server"));
    }
    settings->sync();
}

void TestJsonPathUi::navigatesAndCopiesExactSpansFromTheUnsavedDocument() {
    je::CodeEditor editor;
    editor.setLanguage("jsonc");
    const QString text = QString::fromUtf8("{\"🙂\":0,\n\"item\":1,\n\"item\": [\"中\", /* note */ 2,],\n}");
    editor.setPlainText(text);
    je::JsonPathPanel panel;
    panel.setEditor(&editor);
    panel.resize(650, 240);
    panel.show();
    const Controls ui(&panel);
    QVERIFY(ui.valid());
    QVERIFY(panel.minimumSizeHint().width() < 800);
    ui.submit("$.item");
    QTRY_COMPARE(ui.count(), 2);
    QCOMPARE(ui.cell(1, 0), QString("3"));
    QCOMPARE(ui.cell(1, 1), QString("$['item']"));
    QVERIFY(ui.cell(1, 3).contains("note"));
    ui.table->selectRow(1);
    QVERIFY(ui.path->isEnabled() && ui.value->isEnabled());
    if (QGuiApplication::platformName() == "offscreen") {
        ui.path->click();
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("$['item']"));
        ui.value->click();
        QCOMPARE(QGuiApplication::clipboard()->text(), QString::fromUtf8("[\"中\", /* note */ 2,]"));
    }
    QTest::keyClick(ui.table, Qt::Key_Return);
    QCOMPARE(editor.textCursor().selectionStart(), text.indexOf(u'['));
    QCOMPARE(editor.textCursor().selectedText(), QString::fromUtf8("[\"中\", /* note */ 2,]"));
    QCOMPARE(editor.toPlainText(), text);
    editor.insertPlainText("null");
    QCOMPARE(ui.count(), 0);
    QVERIFY(!ui.path->isEnabled() && !ui.value->isEnabled());
    ui.run->click();
    QTRY_COMPARE(ui.count(), 2);
    QCOMPARE(ui.cell(1, 3), QString("null"));
}

void TestJsonPathUi::distinguishesBadQueriesBadJsonAndNoMatches() {
    je::CodeEditor editor;
    je::JsonPathPanel panel;
    panel.setEditor(&editor);
    panel.show();
    const Controls ui(&panel);
    QVERIFY(ui.valid());
    QVERIFY(!ui.run->isEnabled());
    editor.setLanguage("json");
    editor.setPlainText("{\n\"name\": 2,\n}");
    ui.submit("$.name");
    QTRY_VERIFY(ui.error->isVisible());
    QVERIFY(ui.status->text().contains("JSON"));
    ui.error->click();
    QCOMPARE(editor.textCursor().selectionStart(), editor.toPlainText().indexOf(u'}'));
    editor.setLanguage("jsonc");
    ui.run->click();
    QTRY_COMPARE(ui.count(), 1);
    ui.submit("$.missing");
    QTRY_VERIFY(!ui.stop->isEnabled());
    QCOMPARE(ui.count(), 0);
    QVERIFY(!ui.error->isVisible());
    QVERIFY(!ui.status->text().isEmpty());
    ui.submit("$.name[");
    QTRY_VERIFY(ui.error->isVisible());
    QVERIFY(ui.status->text().contains("JSONPath"));
    ui.error->click();
    QCOMPARE(ui.query->cursorPosition(), ui.query->text().size());
    editor.setLanguage("python");
    QVERIFY(!ui.run->isEnabled());
    QVERIFY(!ui.error->isVisible());
}

void TestJsonPathUi::cancellingAQueuedJobNeverBlocksEditing() {
    je::CodeEditor editor;
    editor.setLanguage("json");
    editor.setPlainText("[1,2]");
    je::JsonPathPanel panel;
    panel.setEditor(&editor);
    panel.show();
    const Controls ui(&panel);
    QVERIFY(ui.valid());
    auto& tasks = je::BackgroundTasks::instance();
    QTRY_VERIFY(tasks.active().isEmpty());
    PausedWorker pause;
    QTRY_VERIFY(pause.started.available() != 0);
    ui.submit("$[*]");
    QVERIFY(ui.stop->isEnabled());
    QTRY_COMPARE(tasks.active().size(), 1);
    tasks.cancel(tasks.active().constFirst().id);
    QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 1000);
    QCOMPARE(ui.count(), 0);
    ui.run->click();
    QVERIFY(ui.stop->isEnabled());
    ui.stop->click();
    QVERIFY(!ui.stop->isEnabled());
    ui.run->click();
    editor.setPlainText("[7,8,9]");
    QVERIFY(!ui.stop->isEnabled());
    ui.submit("$[0]");
    ui.submit("$[-1]");
    pause.resume.release();
    QTRY_COMPARE(ui.count(), 1);
    QCOMPARE(ui.cell(0, 3), QString("9"));
    QTRY_VERIFY(tasks.active().isEmpty());
}

void TestJsonPathUi::destroyingTheDocumentAndPanelRetiresWork() {
    auto& tasks = je::BackgroundTasks::instance();
    QTRY_VERIFY(tasks.active().isEmpty());
    auto editor = std::make_unique<je::CodeEditor>();
    editor->setLanguage("json");
    editor->setPlainText("true");
    auto panel = std::make_unique<je::JsonPathPanel>();
    panel->setEditor(editor.get());
    const Controls ui(panel.get());
    QVERIFY(ui.valid());
    PausedWorker pause;
    QTRY_VERIFY(pause.started.available() > 0);
    ui.submit("$");
    QTRY_COMPARE(tasks.active().size(), 1);
    editor.reset();
    QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 1000);
    QVERIFY(!ui.run->isEnabled());
    je::CodeEditor next;
    next.setLanguage("json");
    next.setPlainText("false");
    panel->setEditor(&next);
    ui.submit("$");
    QTRY_COMPARE(tasks.active().size(), 1);
    panel.reset();
    QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 1000);
    pause.resume.release();
}

void TestJsonPathUi::splitAndSaveAsUseThePrimaryDocumentsLanguage() {
    QTemporaryDir project;
    je::CodeEditor primary;
    primary.setFilePath(project.filePath("data.json"));
    primary.setPlainText("{\"x\":1}");
    je::CodeEditor view(&primary, nullptr);
    je::JsonPathPanel panel;
    panel.setEditor(&view);
    panel.show();
    const Controls ui(&panel);
    QVERIFY(ui.valid());
    ui.submit("$.x");
    QTRY_COMPARE(ui.count(), 1);
    primary.setFilePath(project.filePath("data.txt"));
    QCOMPARE(ui.count(), 0);
    QVERIFY(!ui.run->isEnabled());
    primary.setFilePath(project.filePath("data.jsonc"));
    QVERIFY(ui.run->isEnabled());
    ui.run->click();
    QTRY_COMPARE(ui.count(), 1);
    QVERIFY(primary.saveAs(project.filePath("other.txt"), nullptr));
    QCOMPARE(ui.count(), 0);
    QVERIFY(!ui.run->isEnabled());
}

void TestJsonPathUi::copyingALargeValueIsCancellableAndNeverCopiesAStaleResult() {
    if (QGuiApplication::platformName() != "offscreen") {
        QSKIP("Requires an isolated clipboard.");
    }
    const QString value = u'"' + QString(70 * 1024, u'x') + u'"';
    const QString document = QStringLiteral("{\"payload\":") + value + u'}';
    je::CodeEditor editor;
    editor.setLanguage("json");
    editor.setPlainText(document);
    je::JsonPathPanel panel;
    panel.setEditor(&editor);
    const Controls ui(&panel);
    QVERIFY(ui.valid());
    ui.submit("$.payload");
    QTRY_COMPARE(ui.count(), 1);
    QVERIFY(ui.cell(0, 3).size() < 128);
    auto& tasks = je::BackgroundTasks::instance();
    QTRY_VERIFY(tasks.active().isEmpty());
    auto* clipboard = QGuiApplication::clipboard();
    clipboard->setText("unchanged");
    PausedWorker pause;
    QTRY_VERIFY(pause.started.available() > 0);
    ui.value->click();
    QVERIFY(ui.stop->isEnabled());
    QTRY_COMPARE(tasks.active().size(), 1);
    editor.setPlainText("[]");
    QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), 1000);
    pause.resume.release();
    editor.setPlainText(document);
    ui.run->click();
    QTRY_COMPARE(ui.count(), 1);
    QCOMPARE(clipboard->text(), QString("unchanged"));
    ui.value->click();
    QTRY_COMPARE(clipboard->text(), value);
}

void TestJsonPathUi::examplesPrepareTheQueryAndKeyboardFocusMovesToResults() {
    je::CodeEditor editor;
    editor.setLanguage("json");
    editor.setPlainText("{\"name\":\"Example\"}");
    je::JsonPathPanel panel;
    panel.setEditor(&editor);
    panel.show();
    const Controls ui(&panel);
    QVERIFY(ui.valid());
    auto* examples = panel.findChild<QToolButton*>("jsonPathExamples");
    QVERIFY(examples && examples->menu());
    for (auto* example : examples->menu()->actions()) {
        if (example->text() == "$..name") {
            example->trigger();
        }
    }
    QCOMPARE(ui.query->text(), QString("$..name"));
    QCOMPARE(ui.count(), 0);
    QTest::keyClick(ui.query, Qt::Key_Return);
    QTRY_COMPARE(ui.count(), 1);
    QTest::keyClick(ui.query, Qt::Key_Down);
    QTRY_VERIFY(ui.table->hasFocus());
    QTest::keyClick(ui.table, Qt::Key_Return);
    QCOMPARE(editor.textCursor().selectedText(), QString("\"Example\""));
}

void TestJsonPathUi::largeScanReturnsToTheEventLoopBeforePublishing() {
    const QString text = u'[' + QString("0,").repeated(100000) + QStringLiteral("42]");
    je::CodeEditor editor;
    editor.setLanguage("json");
    editor.setPlainText(text);
    je::JsonPathPanel panel;
    panel.setEditor(&editor);
    const Controls ui(&panel);
    QVERIFY(ui.valid());
    ui.query->setText("$[-1]");
    QSignalSpy published(ui.table->model(), &QAbstractItemModel::modelReset);
    QElapsedTimer timer;
    timer.start();
    ui.run->click();
    qInfo() << "JSONPath submission ns" << timer.nsecsElapsed();
    QCOMPARE(ui.count(), 0);
    QVERIFY(ui.stop->isEnabled());
    QVERIFY(published.wait());
    qInfo() << "JSONPath ready ns" << timer.nsecsElapsed();
    QCOMPARE(ui.count(), 1);
    QCOMPARE(ui.cell(0, 1), QString("$[100000]"));
    QCOMPARE(ui.cell(0, 3), QString("42"));
}

void TestJsonPathUi::mainWindowLazilyKeepsOnePanelWhenLifted() {
    QTemporaryDir project;
    const auto restore = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
    je::MainWindow window;
    window.openProject(project.path());
    window.resize(1100, 700);
    window.show();
    auto* editor = window.openFile(document(project, "sample.json", "{\"x\":1,\"x\":2}"));
    auto* action = window.findChild<QAction*>("jsonPathAction");
    auto* toggle = toolToggle(window);
    auto* tabs = window.findChild<QTabWidget*>("EditorTabs");
    QVERIFY(editor && action && toggle && tabs);
    QVERIFY(!window.findChild<je::JsonPathPanel*>());
    action->trigger();
    auto* panel = window.findChild<je::JsonPathPanel*>();
    QVERIFY(panel);
    const Controls ui(panel);
    QVERIFY(ui.valid());
    QTRY_VERIFY(ui.query->hasFocus());
    ui.submit("$.x");
    QTRY_COMPARE(ui.count(), 2);
    toggle->trigger();
    QCOMPARE(tabs->currentWidget(), panel);
    action->trigger();
    QCOMPARE(window.findChildren<je::JsonPathPanel*>().size(), 1);
    QCOMPARE(tabs->currentWidget(), panel);
    QCOMPARE(ui.count(), 2);
    const auto target = ui.table->visualRect(ui.table->model()->index(1, 1));
    QVERIFY(target.isValid());
    QTest::mouseClick(ui.table->viewport(), Qt::LeftButton, Qt::NoModifier, target.center());
    QCOMPARE(tabs->currentWidget(), editor);
    QCOMPARE(editor->textCursor().selectedText(), QString("2"));
    action->trigger();
    QCOMPARE(tabs->currentWidget(), panel);
    toggle->trigger();
    QCOMPARE(tabs->currentWidget(), editor);
    QCOMPARE(ui.count(), 2);
}

void TestJsonPathUi::switchingAwayAndBackDiscardsPendingResults() {
    QTemporaryDir project;
    const auto restore = qScopeGuard([cwd = QDir::currentPath()] { QDir::setCurrent(cwd); });
    je::MainWindow window;
    window.openProject(project.path());
    window.show();
    auto* first = window.openFile(document(project, "a.json", "[1]"));
    auto* second = window.openFile(document(project, "b.jsonc", "[2,]"));
    auto* tabs = window.findChild<QTabWidget*>("EditorTabs");
    auto* action = window.findChild<QAction*>("jsonPathAction");
    QVERIFY(first && second && action && tabs);
    action->trigger();
    auto* panel = window.findChild<je::JsonPathPanel*>();
    QVERIFY(panel);
    const Controls ui(panel);
    QVERIFY(ui.valid());
    PausedWorker pause;
    QTRY_VERIFY(pause.started.available() > 0);
    ui.submit("$[*]");
    QVERIFY(ui.stop->isEnabled());
    tabs->setCurrentWidget(first);
    QVERIFY(!ui.stop->isEnabled());
    tabs->setCurrentWidget(second);
    QVERIFY(!ui.stop->isEnabled());
    QCOMPARE(ui.count(), 0);
    ui.run->click();
    pause.resume.release();
    QTRY_COMPARE(ui.count(), 1);
    QCOMPARE(ui.cell(0, 3), QString("2"));
    tabs->setCurrentWidget(first);
    QCOMPARE(ui.count(), 0);
    ui.run->click();
    QTRY_COMPARE(ui.count(), 1);
    QCOMPARE(ui.cell(0, 3), QString("1"));
}

QTEST_MAIN(TestJsonPathUi)
#include "test_json_path_ui.moc"
