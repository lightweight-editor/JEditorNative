#include "core/BackgroundTasks.h"
#include "ui/ChartView.h"
#include "ui/ConsoleOutput.h"
#include "ui/ProfilePanel.h"
#include "ui/ProfileResults.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QTableView>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 20000;
using Mode = je::ProfileSession::Mode;
using State = je::ProfileSession::State;

int findRow(QTableView* view, const QString& name) {
    const auto* model = view->model();
    for (int i = 0; i < model->rowCount(); ++i) {
        if (model->index(i, 0).data().toString() == name) {
            return i;
        }
    }
    return -1;
}

je::ProfileReport example() {
    je::ProfileReport report;
    report.state = je::ProfileReport::State::Ready;
    report.functions = {{"main", "/src/app.py", 10, true, 0, {1, 0.1, 1}, {}, {0, 1}},
                        {"work", "/src/lib.py", 15, true, 0, {40, 0.3, 0.4}, {0}, {}},
                        {"library", "/external/library.py", 4, false, 0, {2, 0.4, 0.4}, {1}, {}}};
    report.edges = {{0, 1, {10, 0.2, 0.25}}, {0, 2, {1, 0.3, 0.3}}};
    return report;
}

}  // namespace

class TestProfilePanel : public QObject {
    Q_OBJECT

private slots:
    void filterSortAndOpenSource() {
        je::ProfileResults view(example());
        auto* table = view.findChild<QTableView*>("profileFunctions");
        auto* filter = view.findChild<QLineEdit*>("profileFilter");
        auto* project = view.findChild<QCheckBox*>("profileProject");
        auto* chart = view.findChild<je::ChartView*>();
        QVERIFY(table && filter && project && chart);
        QTRY_COMPARE(table->model()->rowCount(), 2);
        QCOMPARE(findRow(table, "work"), 0);
        QCOMPARE(chart->series().points.size(), 2);
        chart->pointActivated(0);
        QCOMPARE(table->currentIndex().data().toString(), "main");
        project->setChecked(false);
        QTRY_COMPARE(table->model()->rowCount(), 3);
        table->sortByColumn(static_cast<int>(je::ProfileColumn::Calls), Qt::AscendingOrder);
        QTRY_COMPARE(findRow(table, "main"), 0);
        QCOMPARE(findRow(table, "library"), 1);
        filter->setText("external");
        filter->setText("LIB.PY");
        QTRY_COMPARE(table->model()->rowCount(), 1);
        QCOMPARE(findRow(table, "work"), 0);
        QSignalSpy source(&view, &je::ProfileResults::sourceRequested);
        table->activated(table->model()->index(0, 0));
        QCOMPARE(source.size(), 1);
        QCOMPARE(source.first().at(0).toString(), "/src/lib.py");
        QCOMPARE(source.first().at(1).toInt(), 15);
    }

    void sampledReportsHideCallCounts() {
        auto report = example();
        report.profiler = je::ProfilerKind::Pyinstrument;
        report.counted = false;
        for (auto& function : report.functions) {
            function.timing.calls = 0;
        }
        for (auto& edge : report.edges) {
            edge.timing.calls = 0;
        }
        je::ProfileResults view(report);
        auto* table = view.findChild<QTableView*>("profileFunctions");
        auto* links = view.findChild<QTableView*>("profileRelations");
        QVERIFY(table && links);
        const int calls = static_cast<int>(je::ProfileColumn::Calls);
        QVERIFY(table->isColumnHidden(calls));
        QVERIFY(links->isColumnHidden(calls));
        QTRY_COMPARE(table->model()->rowCount(), 2);
        const auto tip = table->model()->index(0, 0).data(Qt::ToolTipRole).toString();
        QVERIFY(!tip.contains("per call"));
        report.functions.clear();
        report.edges.clear();
        je::ProfileResults empty(report);
        auto* message = empty.findChild<QLabel*>("profileEmpty");
        QVERIFY(message);
        QTRY_COMPARE(message->text(), "No samples recorded");
        je::ProfileResults counted(example());
        QVERIFY(!counted.findChild<QTableView*>("profileFunctions")->isColumnHidden(calls));
    }

    void followAndReturnThroughTheCallGraph() {
        je::ProfileResults view(example());
        auto* table = view.findChild<QTableView*>("profileFunctions");
        auto* links = view.findChild<QTableView*>("profileRelations");
        auto* mode = view.findChild<QComboBox*>("profileDetails");
        auto* back = view.findChild<QToolButton*>("profileBack");
        QVERIFY(table && links && mode && back);
        QTRY_COMPARE(table->model()->rowCount(), 2);
        table->setCurrentIndex(table->model()->index(findRow(table, "work"), 0));
        mode->setCurrentIndex(1);
        QTRY_COMPARE(links->model()->rowCount(), 1);
        QCOMPARE(findRow(links, "main"), 0);
        QCOMPARE(links->model()->index(0, 1).data().toLongLong(), 10);
        links->activated(links->model()->index(0, 0));
        QTRY_COMPARE(table->currentIndex().data().toString(), "main");
        mode->setCurrentIndex(2);
        QTRY_COMPARE(links->model()->rowCount(), 2);
        links->activated(links->model()->index(findRow(links, "library"), 0));
        QTRY_COMPARE(table->currentIndex().data().toString(), "library");
        QVERIFY(back->isEnabled());
        back->click();
        QTRY_COMPARE(table->currentIndex().data().toString(), "main");
    }

    void simultaneousRunsAndClosingTabs() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("no test interpreter");
        }
        QTemporaryDir dir;
        QFile script(dir.filePath("sample.py"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("def calculate(n): return n * 2\nprint(calculate(21))\n");
        script.close();
        const auto config = je::configForFile(script.fileName());
        const auto command = je::buildRunCommand(config, dir.path(), python, QProcessEnvironment::systemEnvironment());
        je::ProfilePanel panel;
        auto* tabs = panel.findChild<QTabWidget*>();
        QVERIFY(tabs);
        auto* profile = panel.run(config, command, dir.path(), Mode::Profile, 1);
        auto* benchmark = panel.run(config, command, dir.path(), Mode::Benchmark, 2);
        QVERIFY(profile && benchmark);
        QCOMPARE(tabs->count(), 2);
        QVERIFY(!panel.capacityError().isEmpty());
        QVERIFY(!panel.run(config, command, dir.path(), Mode::Profile, 1));
        QTRY_VERIFY_WITH_TIMEOUT(!profile->active() && !benchmark->active(), kTimeoutMs);
        QCOMPARE(profile->state(), State::Finished);
        QCOMPARE(benchmark->state(), State::Finished);
        QVERIFY(panel.capacityError().isEmpty());
        auto* functions = tabs->widget(0)->findChild<QTableView*>("profileFunctions");
        auto* graph = tabs->widget(1)->findChild<je::ChartView*>();
        auto* output = tabs->widget(0)->findChild<je::ConsoleOutput*>();
        QVERIFY(functions && graph && output);
        QVERIFY(output->toPlainText().contains("42"));
        QTRY_VERIFY(findRow(functions, "calculate") >= 0);
        QCOMPARE(graph->series().points.size(), 2);
        QCOMPARE(graph->series().points.first().y, benchmark->samples().first());
        QSignalSpy source(&panel, &je::ProfilePanel::sourceRequested);
        functions->activated(functions->model()->index(findRow(functions, "calculate"), 0));
        QCOMPARE(source.size(), 1);
        QCOMPARE(source.first().at(0).toString(), script.fileName());
        tabs->tabCloseRequested(0);
        QCOMPARE(tabs->count(), 1);
        QVERIFY(panel.run(config, command, dir.path(), Mode::Profile, 1));
        panel.clear();
        QCOMPARE(tabs->count(), 0);
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }
};

QTEST_MAIN(TestProfilePanel)
#include "test_profile_panel.moc"
