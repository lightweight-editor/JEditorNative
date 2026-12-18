#include "core/BackgroundTasks.h"
#include "core/Notebook.h"
#include "core/NotebookKernel.h"
#include "ui/CodeEditor.h"
#include "ui/NotebookOutput.h"
#include "ui/NotebookWindow.h"

#include <QAction>
#include <QFile>
#include <QJsonDocument>
#include <QListView>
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

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestNotebook)
#include "test_notebook.moc"
