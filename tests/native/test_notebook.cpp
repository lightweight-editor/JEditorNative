#include "core/BackgroundTasks.h"
#include "core/Notebook.h"
#include "core/NotebookKernel.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "core/NotebookWidgets.h"
#include "ui/NotebookOutput.h"
#include "ui/NotebookWidgetView.h"
#include "ui/WidgetHostClient.h"
#include "ui/NotebookWindow.h"

#include <QAction>
#include <QDockWidget>
#include <QFile>
#include <QJsonDocument>
#include <QComboBox>
#include <QLabel>
#include <QListView>
#include <QMenuBar>
#include <QPushButton>
#include <QSlider>
#include <QSaveFile>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>

namespace {

bool writeFile(const QString& path, const QByteArray& data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QAction* action(QWidget* parent, const QString& text) {
    for (auto* candidate : parent->findChildren<QAction*>()) {
        if (candidate->text() == text) {
            return candidate;
        }
    }
    return nullptr;
}

}  // namespace

class TestNotebook : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void init() { je::openSettings()->clear(); }

    void outputCoalescesRapidCellChangesAndCancelsRendering() {
        je::NotebookOutput output;
        auto cell = je::NotebookCell::create(je::NotebookCell::Kind::Markdown);
        auto& tasks = je::BackgroundTasks::instance();
        const auto baseline = tasks.active().size();
        for (int i = 0; i < 100; ++i) {
            cell.source = QString("# Heading %1").arg(i);
            output.display(cell);
        }
        QCOMPARE(tasks.active().size(), baseline + 1);
        QTRY_COMPARE(output.toPlainText().trimmed(), QString("Heading 99"));
        QTRY_COMPARE(tasks.active().size(), baseline);
        cell.source = "# Do not show";
        output.display(cell);
        QCOMPARE(tasks.active().size(), baseline + 1);
        tasks.cancel(tasks.active().last().id);
        QTRY_COMPARE(tasks.active().size(), baseline);
        QCOMPARE(output.toPlainText().trimmed(), QString("Heading 99"));
        output.display(cell);
        output.resetOutput();
        QTRY_COMPARE(tasks.active().size(), baseline);
        QVERIFY(output.isHidden());
        QVERIFY(output.document()->isEmpty());
    }

    void htmlOutputRendersTablesWithoutScriptsOrStyles() {
        je::NotebookOutput output;
        auto cell = je::NotebookCell::create(je::NotebookCell::Kind::Code);
        const QString table = "<style scoped>.dataframe td { color: red; }</style>"
                              "<table class=\"dataframe\" border=\"1\"><thead><tr><th></th><th>price</th></tr></thead>"
                              "<tbody><tr><th>0</th><td>1.5</td></tr></tbody></table>"
                              "<img src=\"file:///C:/secret.png\"><script>alert('x')</script><script>never closed";
        const QJsonObject html{{"output_type", "execute_result"},
                               {"data", QJsonObject{{"text/html", table}, {"text/plain", "   price\n0    1.5"}}}};
        const QJsonObject huge{{"output_type", "display_data"},
                               {"data", QJsonObject{{"text/html", QString(300 * 1024, u'x')}, {"text/plain", "plain fallback"}}}};
        cell.setResult(QJsonArray{html, huge}, 1);
        output.display(cell);
        QTRY_VERIFY(output.toPlainText().contains("1.5"));
        const QString text = output.toPlainText();
        QVERIFY(text.contains("price"));
        QVERIFY(text.contains("plain fallback"));
        QVERIFY(!text.contains("alert") && !text.contains("color") && !text.contains("never closed"));
        QVERIFY(!text.contains("0    1.5"));
        QVERIFY(output.document()->toHtml().contains("<table"));
    }

    void roundTripPreservesMetadataAndUnknownFields() {
        QTemporaryDir dir;
        const QString path = dir.filePath("中文.ipynb");
        const QByteArray bytes = R"j({
            "nbformat":4,"nbformat_minor":5,"metadata":{"vendor":{"theme":"night"}},"extension":42,
            "cells":[
                {"cell_type":"raw","id":"a","source":["raw"],"metadata":{"custom":45}},
                {"cell_type":"markdown","id":"b","metadata":{},"attachments":{"a":{"image/png":"AAA="}},
                 "source":["# 摘要\n","第二行"]},
                {"cell_type":"code","id":"c","metadata":{},"execution_count":7,"source":"print('hi')",
                 "outputs":[{"output_type":"stream","name":"stdout","text":["hi\n"]}]}
            ]
        })j";
        QVERIFY(writeFile(path, bytes));
        auto loaded = je::readNotebook(path);
        QVERIFY2(loaded.error.isEmpty(), qPrintable(loaded.error));
        QCOMPARE(loaded.notebook.cells.size(), 3);
        QCOMPARE(loaded.notebook.cells.at(1).source, QString("# 摘要\n第二行"));
        QCOMPARE(QJsonDocument::fromJson(loaded.notebook.serialize()), QJsonDocument::fromJson(bytes));
        loaded.notebook.cells[1].source += QStringLiteral("\n修改");
        loaded.notebook.cells.move(1, 0);
        const auto saved = je::writeNotebook(path, loaded.notebook, loaded.diskHash);
        QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
        const auto again = je::readNotebook(path);
        QCOMPARE(again.diskHash, saved.diskHash);
        QCOMPARE(again.notebook.metadata, loaded.notebook.metadata);
        QCOMPARE(again.notebook.cells.at(0).source, loaded.notebook.cells.at(0).source);
        QCOMPARE(again.notebook.cells.at(0).record.value("attachments"), loaded.notebook.cells.at(0).record.value("attachments"));
        QCOMPARE(again.notebook.cells.at(2).outputs(), loaded.notebook.cells.at(2).outputs());
    }

    void rejectInvalidInputAndExternalChanges() {
        QTemporaryDir dir;
        const QString path = dir.filePath("mixed.ipynb");
        const auto notebook = je::Notebook::blank();
        QVERIFY(je::writeNotebook(path, notebook, {}).error.isEmpty());
        const auto initial = je::readNotebook(path);
        QVERIFY(!initial.diskHash.isEmpty());
        QVERIFY(!je::writeNotebook(path, notebook, {}).error.isEmpty());
        const auto invalid = QByteArray(R"j({"nbformat":4,"cells":[{"cell_type":"markdown","source":[1]}]})j");
        QVERIFY(writeFile(path, invalid));
        QVERIFY(!je::readNotebook(path).error.isEmpty());
        QVERIFY(!je::writeNotebook(path, notebook, initial.diskHash).error.isEmpty());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), invalid);
    }

    void notebookRemembersIndependentCellAndOutputDocks() {
        QTemporaryDir dir;
        const QString path = dir.filePath("docks.ipynb");
        auto notebook = je::Notebook::blank();
        notebook.cells[0].source = "print(42)";
        notebook.cells[0].setResult({QJsonObject{{"output_type", "stream"}, {"name", "stdout"}, {"text", "42"}}}, 1);
        QVERIFY(je::writeNotebook(path, notebook, {}).error.isEmpty());
        QPointer<je::NotebookWindow> window = je::NotebookWindow::open(path, {});
        auto* cells = window->findChild<QDockWidget*>("NotebookCellsDock");
        auto* output = window->findChild<QDockWidget*>("NotebookOutputDock");
        auto* editor = qobject_cast<je::CodeEditor*>(window->centralWidget());
        QVERIFY(cells && output && editor);
        QTRY_COMPARE(editor->toPlainText(), QString("print(42)"));
        QCOMPARE(window->dockWidgetArea(cells), Qt::LeftDockWidgetArea);
        QCOMPARE(window->dockWidgetArea(output), Qt::BottomDockWidgetArea);
        window->addDockWidget(Qt::RightDockWidgetArea, cells);
        output->setFloating(true);
        QVERIFY(output->isFloating());
        QVERIFY(cells->close());
        QVERIFY(!cells->isVisible());
        QVERIFY(output->isVisible());
        QVERIFY(window->close());
        QTRY_VERIFY(window.isNull());

        window = je::NotebookWindow::open(path, {});
        cells = window->findChild<QDockWidget*>("NotebookCellsDock");
        output = window->findChild<QDockWidget*>("NotebookOutputDock");
        QVERIFY(cells && output);
        QCOMPARE(window->dockWidgetArea(cells), Qt::RightDockWidgetArea);
        QVERIFY(cells->isHidden());
        QVERIFY(output->isFloating());
        auto* results = output->findChild<QTextBrowser*>();
        QVERIFY(results);
        QTRY_COMPARE(results->toPlainText(), QString("42"));
        auto* view = action(window->menuBar(), "&View");
        QVERIFY(view && view->menu());
        QVERIFY(view->menu()->actions().contains(cells->toggleViewAction()));
        QVERIFY(view->menu()->actions().contains(output->toggleViewAction()));
        cells->toggleViewAction()->trigger();
        QVERIFY(cells->isVisible());
        output->setFloating(false);
        QCOMPARE(window->dockWidgetArea(output), Qt::BottomDockWidgetArea);
        QVERIFY(window->close());
        QTRY_VERIFY(window.isNull());
    }

    void editReorderAndSaveThroughTheWindow() {
        QTemporaryDir dir;
        const QString path = dir.filePath("notes.ipynb");
        QPointer<je::NotebookWindow> window = je::NotebookWindow::open(path, {}, true);
        auto* editor = window->findChild<je::CodeEditor*>();
        auto* cells = window->findChild<QListView*>();
        auto* output = window->findChild<QTextBrowser*>();
        QVERIFY(editor && cells && output);
        QVERIFY(window->isWindowModified());
        QCOMPARE(cells->model()->rowCount(), 1);
        editor->insertPlainText("x = 1");
        auto* add = action(window, "+ Markdown");
        auto* up = action(window, "Move cell up");
        auto* save = action(window, "Save");
        QVERIFY(add && up && save);
        add->trigger();
        QCOMPARE(editor->languageId(), QString("markdown"));
        editor->insertPlainText("# Heading");
        QTRY_COMPARE(output->toPlainText(), QString("Heading"));
        up->trigger();
        QCOMPARE(cells->currentIndex().row(), 0);
        save->trigger();
        QTRY_VERIFY(!window->isWindowModified());
        const auto result = je::readNotebook(path);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.notebook.cells.size(), 2);
        QCOMPARE(result.notebook.cells.at(0).source, QString("# Heading"));
        QCOMPARE(result.notebook.cells.at(1).source, QString("x = 1"));
        QVERIFY(window->close());
        QTRY_VERIFY(window.isNull());
    }

    void openAndCloseWithoutExecuting() {
        QTemporaryDir dir;
        const QString path = dir.filePath("untrusted.ipynb");
        auto notebook = je::Notebook::blank();
        notebook.cells[0].source = "raise RuntimeError('Do not run me')";
        notebook.cells[0].setResult({QJsonObject{{"output_type", "stream"}, {"name", "stdout"}, {"text", "previous"}}}, 1);
        QVERIFY(je::writeNotebook(path, notebook, {}).error.isEmpty());
        QPointer<je::NotebookWindow> window = je::NotebookWindow::open(path, "nonexistent");
        auto* output = window->findChild<QTextBrowser*>();
        QVERIFY(output);
        QTRY_COMPARE(output->toPlainText(), QString("previous"));
        QVERIFY(!window->isWindowModified());
        QVERIFY(!action(window, "Stop kernel")->isEnabled());
        QCOMPARE(je::NotebookWindow::open(path, {}), window.data());
        QVERIFY(window->close());
        QTRY_VERIFY(window.isNull());
        window = je::NotebookWindow::open(path, {});
        QVERIFY(window->close());
        QTRY_VERIFY(window.isNull());
        QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    }

    void runAllStopsAtErrorAndPersistsResults() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_NOTEBOOK_PYTHON");
        if (python.isEmpty()) {
            QSKIP("Set JEDITOR_TEST_NOTEBOOK_PYTHON to a Python with jupyter_client and ipykernel.");
        }
        QTemporaryDir dir;
        const QString path = dir.filePath("run.ipynb");
        auto notebook = je::Notebook::blank();
        notebook.cells[0].source = "x = 6";
        notebook.cells.append(je::NotebookCell::create(je::NotebookCell::Kind::Markdown));
        for (const auto& source : QStringList{"x * 7", "1 / 0", "print('unexpected')"}) {
            auto cell = je::NotebookCell::create(je::NotebookCell::Kind::Code);
            cell.source = source;
            notebook.cells.append(cell);
        }
        QVERIFY(je::writeNotebook(path, notebook, {}).error.isEmpty());
        QPointer<je::NotebookWindow> window = je::NotebookWindow::open(path, python);
        auto* run = action(window, "Run all");
        auto* stop = action(window, "Stop kernel");
        auto* save = action(window, "Save");
        QVERIFY(run && stop && save);
        QTRY_VERIFY(run->isEnabled());
        run->trigger();
        QVERIFY(!save->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 45000);
        QCOMPARE(window->statusBar()->currentMessage(), QString("Cell 4 failed."));
        QVERIFY(stop->isEnabled());
        QSignalSpy stopped(window->findChild<je::NotebookKernel*>(), &je::NotebookKernel::shutdownFinished);
        stop->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(stopped.size(), 1, 10000);
        save->trigger();
        QTRY_VERIFY(!window->isWindowModified());
        const auto result = je::readNotebook(path);
        QVERIFY(result.error.isEmpty());
        const auto& cells = result.notebook.cells;
        QCOMPARE(cells.at(2).outputs().first().toObject().value("data").toObject().value("text/plain").toString(), QString("42"));
        QCOMPARE(cells.at(3).outputs().first().toObject().value("ename").toString(), QString("ZeroDivisionError"));
        QVERIFY(cells.at(4).outputs().isEmpty());
        QVERIFY(window->close());
        QTRY_VERIFY(window.isNull());
    }

    void persistentKernelAndRecovery() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_NOTEBOOK_PYTHON");
        if (python.isEmpty()) {
            QSKIP("Set JEDITOR_TEST_NOTEBOOK_PYTHON to a Python with jupyter_client and ipykernel.");
        }
        QTemporaryDir dir;
        je::NotebookKernel kernel;
        QSignalSpy results(&kernel, &je::NotebookKernel::completed);
        QSignalSpy errors(&kernel, &je::NotebookKernel::failed);
        QVERIFY(kernel.execute(python, dir.path(), "answer = 21\nprint('中文')"));
        QVERIFY(!kernel.execute(python, dir.path(), "pass"));
        QTRY_VERIFY_WITH_TIMEOUT(!results.isEmpty() || !errors.isEmpty(), 45000);
        QVERIFY2(errors.isEmpty(), errors.isEmpty() ? "" : qPrintable(errors.first().first().toString()));
        const auto first = results.takeFirst();
        QCOMPARE(first.at(0).toJsonArray().first().toObject().value("text").toString(), QString("中文\n"));
        QVERIFY(kernel.execute(python, dir.path(), "1 / 0"));
        QTRY_VERIFY_WITH_TIMEOUT(!results.isEmpty(), 15000);
        const auto failure = results.takeFirst();
        QVERIFY(!failure.at(2).toBool());
        QCOMPARE(failure.at(0).toJsonArray().first().toObject().value("ename").toString(), QString("ZeroDivisionError"));
        QVERIFY(kernel.execute(python, dir.path(), "answer * 2"));
        QTRY_VERIFY_WITH_TIMEOUT(!results.isEmpty(), 15000);
        const auto second = results.takeFirst();
        QCOMPARE(second.at(0).toJsonArray().first().toObject().value("data").toObject().value("text/plain").toString(), QString("42"));
        QSignalSpy prompts(&kernel, &je::NotebookKernel::inputRequested);
        QVERIFY(kernel.execute(python, dir.path(), "name = input('Who? ')\nprint('hi ' + name)"));
        QTRY_VERIFY_WITH_TIMEOUT(!prompts.isEmpty(), 15000);
        QCOMPARE(prompts.first().at(0).toString(), QString("Who? "));
        QVERIFY(!prompts.first().at(1).toBool());
        QVERIFY(kernel.provideInput("Ada"));
        QTRY_VERIFY_WITH_TIMEOUT(!results.isEmpty(), 15000);
        QVERIFY(QJsonDocument(results.takeFirst().at(0).toJsonArray()).toJson().contains("hi Ada"));
        QVERIFY(kernel.execute(python, dir.path(), "import time; time.sleep(120)"));
        QSignalSpy stopped(&kernel, &je::NotebookKernel::shutdownFinished);
        kernel.stop();
        QVERIFY(!kernel.active());
        QTRY_COMPARE_WITH_TIMEOUT(stopped.size(), 1, 10000);
        QVERIFY(errors.isEmpty());
    }

    void widgetStoreFollowsTheCommProtocol() {
        je::WidgetStore store;
        QString id;
        const auto open = [&store, &id](const QString& comm, const QJsonObject& state) {
            return store.apply("comm_open", {{"comm_id", comm}, {"target_name", "jupyter.widget"}, {"data", QJsonObject{{"state", state}}}}, &id);
        };
        QCOMPARE(open("s", {{"_model_name", "IntSliderModel"}, {"value", 3}, {"min", 0}, {"max", 10}}), je::WidgetStore::Change::Structure);
        QCOMPARE(open("box", {{"_model_name", "VBoxModel"}, {"children", QJsonArray{"IPY_MODEL_s", "bad"}}}), je::WidgetStore::Change::Structure);
        QVERIFY(store.apply("comm_open", {{"comm_id", "x"}, {"target_name", "other"}}, &id) == je::WidgetStore::Change::None);
        QCOMPARE(je::WidgetStore::children(*store.model("box")), QStringList{"s"});
        const auto update = [&store, &id](const QString& comm, const QString& method, const QJsonObject& state) {
            return store.apply("comm_msg", {{"comm_id", comm}, {"data", QJsonObject{{"method", method}, {"state", state}}}}, &id);
        };
        QCOMPARE(update("s", "update", {{"value", 5}}), je::WidgetStore::Change::Value);
        QCOMPARE(store.model("s")->state.value("value").toInt(), 5);
        QCOMPARE(update("s", "echo_update", {{"value", 6}}), je::WidgetStore::Change::None);
        QCOMPARE(store.model("s")->state.value("value").toInt(), 6);
        QCOMPARE(update("box", "update", {{"children", QJsonArray{}}}), je::WidgetStore::Change::Structure);
        QCOMPARE(update("missing", "update", {{"value", 1}}), je::WidgetStore::Change::None);
        QCOMPARE(store.apply("comm_close", {{"comm_id", "s"}}, &id), je::WidgetStore::Change::Structure);
        QVERIFY(!store.model("s"));
        QCOMPARE(je::WidgetStore::viewModelId({{"application/vnd.jupyter.widget-view+json", QJsonObject{{"model_id", "abc"}}}}), QString("abc"));
        QCOMPARE(je::WidgetStore::clickMessage().value("content").toObject().value("event").toString(), QString("click"));
        const QString script = je::WidgetStore::embedScript("0abc", "C:\\tmp\\it's \"x\".html");
        QVERIFY(script.contains("__jeditor_embed(\"C:\\\\tmp\\\\it's \\\"x\\\".html\", '0abc')"));
        QVERIFY(je::WidgetStore::embedScript("'); import os; ('", "x").isEmpty());
    }

    void widgetViewDrawsNativeControlsAndSendsChanges() {
        je::WidgetStore store;
        QString id;
        const auto open = [&store, &id](const QString& comm, const QJsonObject& state) {
            store.apply("comm_open", {{"comm_id", comm}, {"target_name", "jupyter.widget"}, {"data", QJsonObject{{"state", state}}}}, &id);
        };
        open("s", {{"_model_name", "IntSliderModel"}, {"value", 3}, {"min", 0}, {"max", 10}, {"step", 1}, {"description", "n"}});
        open("l", {{"_model_name", "LabelModel"}, {"value", "x"}});
        open("d", {{"_model_name", "DropdownModel"}, {"_options_labels", QJsonArray{"a", "b"}}, {"index", 0}});
        open("b", {{"_model_name", "ButtonModel"}, {"description", "Go"}});
        open("v", {{"_model_name", "VBoxModel"}, {"children", QJsonArray{"IPY_MODEL_s", "IPY_MODEL_l", "IPY_MODEL_d", "IPY_MODEL_b"}}});
        QList<std::pair<QString, QJsonObject>> sent;
        je::NotebookWidgetView view(store, [&sent](const QString& model, const QJsonObject& data) { sent.append({model, data}); });
        view.showModels({"v"});
        QVERIFY(!view.isHidden());
        auto* slider = view.findChild<QSlider*>();
        QVERIFY(slider);
        QCOMPARE(slider->value(), 3);
        slider->setValue(7);
        QCOMPARE(sent.last().first, QString("s"));
        QCOMPARE(sent.last().second.value("state").toObject().value("value").toInt(), 7);
        // 核心改了標籤：只更新那個控制項，滑桿不被重建 / The kernel changes the label: only that control updates.
        store.apply("comm_msg", {{"comm_id", "l"}, {"data", QJsonObject{{"method", "update"}, {"state", QJsonObject{{"value", "14"}}}}}}, &id);
        view.modelChanged("l", je::WidgetStore::Change::Value);
        QCOMPARE(view.findChild<QSlider*>(), slider);
        bool labelled = false;
        for (auto* label : view.findChildren<QLabel*>()) {
            labelled = labelled || label->text() == "14";
        }
        QVERIFY(labelled);
        view.findChild<QComboBox*>()->setCurrentIndex(1);
        QCOMPARE(sent.last().second.value("state").toObject().value("index").toInt(), 1);
        for (auto* button : view.findChildren<QPushButton*>()) {
            if (button->text() == "Go") {
                button->click();
            }
        }
        QCOMPARE(sent.last().second.value("method").toString(), QString("custom"));
        // 自帶 JavaScript 的元件：提供在瀏覽器開啟 / A widget with its own JavaScript offers Open in Browser.
        open("f", {{"_model_name", "FigureModel"}, {"_view_name", "Figure"}});
        view.setLiveAvailable(true);
        view.showModels({"f"});
        QSignalSpy live(&view, &je::NotebookWidgetView::openLive);
        view.findChild<QPushButton*>("widgetOpenLive")->click();
        QCOMPARE(live.first().first().toString(), QString("f"));
        QSignalSpy browser(&view, &je::NotebookWidgetView::openInBrowser);
        auto* export_ = view.findChild<QPushButton*>("widgetOpenInBrowser");
        QVERIFY(export_);
        export_->click();
        QCOMPARE(browser.first().first().toString(), QString("f"));
        view.showModels({});
        QVERIFY(view.isHidden());
    }

    void realKernelWidgetsRoundTrip() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_NOTEBOOK_PYTHON");
        if (python.isEmpty()) {
            QSKIP("Set JEDITOR_TEST_NOTEBOOK_PYTHON to a Python with jupyter_client, ipykernel and ipywidgets.");
        }
        QTemporaryDir dir;
        je::NotebookKernel kernel;
        je::WidgetStore store;
        QSignalSpy results(&kernel, &je::NotebookKernel::completed);
        connect(&kernel, &je::NotebookKernel::commReceived, &kernel, [&store](const QString& kind, const QJsonObject& content) {
            QString id;
            store.apply(kind, content, &id);
        });
        QVERIFY(kernel.execute(python, dir.path(),
                               "import ipywidgets as w\n"
                               "s = w.IntSlider(value=3, max=10)\n"
                               "l = w.Label('x')\n"
                               "s.observe(lambda c: setattr(l, 'value', str(c['new'] * 2)), 'value')\n"
                               "w.VBox([s, l])"));
        QTRY_VERIFY_WITH_TIMEOUT(!results.isEmpty(), 60000);
        QString box;
        for (const auto& output : results.first().at(0).toJsonArray()) {
            box = je::WidgetStore::viewModelId(output.toObject().value("data").toObject());
        }
        QVERIFY2(store.model(box), "ipywidgets is not installed in JEDITOR_TEST_NOTEBOOK_PYTHON");
        const QStringList children = je::WidgetStore::children(*store.model(box));
        QCOMPARE(children.size(), 2);
        QVERIFY(kernel.sendComm(children.first(), je::WidgetStore::updateMessage({{"value", 7}})));
        QTRY_COMPARE_WITH_TIMEOUT(store.model(children.last())->state.value("value").toString(), QString("14"), 15000);
        QCOMPARE(store.model(children.first())->state.value("value").toInt(), 7);
        // 匯出成瀏覽器可開的 HTML，含元件狀態 / Export to HTML a browser can open, with the widget state.
        QSignalSpy silent(&kernel, &je::NotebookKernel::silentFinished);
        const QString page = dir.filePath("widget.html");
        QVERIFY(kernel.runSilently(je::WidgetStore::embedScript(box, page)));
        QTRY_VERIFY_WITH_TIMEOUT(!silent.isEmpty(), 15000);
        QVERIFY2(silent.first().at(0).toBool(), qPrintable(silent.first().at(1).toString()));
        QFile html(page);
        QVERIFY(html.open(QIODevice::ReadOnly));
        const QByteArray content = html.readAll();
        QVERIFY(content.contains("application/vnd.jupyter.widget-state+json"));
        QVERIFY(content.contains(box.toUtf8()));
        html.close();
        QVERIFY(kernel.runSilently(je::WidgetStore::embedScript("ffff", page)));
        QTRY_COMPARE_WITH_TIMEOUT(silent.size(), 2, 15000);
        QVERIFY(!silent.last().at(0).toBool());
        // 給內嵌即時畫面的狀態：管理器格式加上要顯示的模型 / State for the embedded live view: manager format plus the view.
        const QString statePath = dir.filePath("state.json");
        QVERIFY(kernel.runSilently(je::WidgetStore::stateScript(box, statePath)));
        QTRY_COMPARE_WITH_TIMEOUT(silent.size(), 3, 15000);
        QVERIFY2(silent.last().at(0).toBool(), qPrintable(silent.last().at(1).toString()));
        QFile stateFile(statePath);
        QVERIFY(stateFile.open(QIODevice::ReadOnly));
        const QJsonObject spec = QJsonDocument::fromJson(stateFile.readAll()).object();
        QCOMPARE(spec.value("view").toString(), box);
        QCOMPARE(spec.value("state").toObject().value("version_major").toInt(), 2);
        QVERIFY(spec.value("state").toObject().value("state").toObject().contains(children.first()));
        kernel.stop();
    }

    void liveWidgetViewTalksToTheRealKernel() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_NOTEBOOK_PYTHON");
        const auto helper = qEnvironmentVariable("JEDITOR_TEST_WIDGETS_HELPER");
        if (python.isEmpty() || helper.isEmpty()) {
            QSKIP("Set JEDITOR_TEST_NOTEBOOK_PYTHON and JEDITOR_TEST_WIDGETS_HELPER (an installed JEditorWidgets.exe).");
        }
        qputenv("JEDITOR_WIDGETS_TEST", "1");
        QTemporaryDir dir;
        je::NotebookKernel kernel;
        je::WidgetStore store;
        je::WidgetHostClient host(nullptr, helper);
        QSignalSpy results(&kernel, &je::NotebookKernel::completed);
        QSignalSpy silent(&kernel, &je::NotebookKernel::silentFinished);
        QSignalSpy ready(&host, &je::WidgetHostClient::ready);
        QSignalSpy logs(&host, &je::WidgetHostClient::message);
        connect(&kernel, &je::NotebookKernel::commReceived, &kernel, [&store, &host](const QString& kind, const QJsonObject& content) {
            QString id;
            store.apply(kind, content, &id);
            host.forward(kind, content);
        });
        connect(&host, &je::WidgetHostClient::commSend, &kernel, [&kernel](const QString& id, const QJsonObject& data, const QJsonArray& buffers) {
            kernel.sendComm(id, data, buffers);
        });
        QVERIFY(kernel.execute(python, dir.path(),
                               "import ipywidgets as w\n"
                               "s = w.IntSlider(value=3, max=10)\n"
                               "l = w.Label('x')\n"
                               "s.observe(lambda c: setattr(l, 'value', str(c['new'] * 2)), 'value')\n"
                               "w.VBox([s, l])"));
        QTRY_VERIFY_WITH_TIMEOUT(!results.isEmpty(), 60000);
        QString box;
        for (const auto& output : results.first().at(0).toJsonArray()) {
            box = je::WidgetStore::viewModelId(output.toObject().value("data").toObject());
        }
        const QStringList children = je::WidgetStore::children(*store.model(box));
        const QString statePath = dir.filePath("state.json");
        QVERIFY(kernel.runSilently(je::WidgetStore::stateScript(box, statePath)));
        QTRY_VERIFY_WITH_TIMEOUT(!silent.isEmpty() && silent.first().at(0).toBool(), 15000);
        QFile state(statePath);
        QVERIFY(state.open(QIODevice::ReadOnly));
        host.show(box, "test", QJsonDocument::fromJson(state.readAll()).object());
        QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), 60000);
        // 在頁面上把滑桿改成 7：核心的 observe 把標籤改成 14，再回到頁面
        // Move the slider to 7 on the page: the kernel's observer sets the label to 14, which comes back to the page.
        host.evaluateForTest(box, QStringLiteral("jeditorManager.get_model('%1').then(m => { m.set('value', 7); m.save_changes(); })").arg(children.first()));
        QTRY_COMPARE_WITH_TIMEOUT(store.model(children.last())->state.value("value").toString(), QString("14"), 30000);
        host.evaluateForTest(box, QStringLiteral("new QWebChannel(qt.webChannelTransport, c => jeditorManager.get_model('%1')"
                                                 ".then(m => c.objects.host.log('label=' + m.get('value'))));").arg(children.last()));
        QTRY_VERIFY_WITH_TIMEOUT(!logs.isEmpty() && logs.last().first().toString() == "label=14", 30000);
        host.stop();
        kernel.stop();
        qunsetenv("JEDITOR_WIDGETS_TEST");
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestNotebook)
#include "test_notebook.moc"
