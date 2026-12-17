#include "core/BackgroundTasks.h"
#include "ui/ChartPanel.h"
#include "ui/ChartView.h"

#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QStackedWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 15000;

}  // namespace

class TestCharts : public QObject {
    Q_OBJECT

private slots:
    void chooseAxesAndInspectOriginalRows() {
        je::ChartPanel panel;
        auto* chart = panel.findChild<je::ChartView*>();
        auto* table = panel.findChild<QTableView*>();
        auto* x = panel.findChild<QComboBox*>("chartXAxis");
        auto* y = panel.findChild<QComboBox*>("chartYAxis");
        auto* style = panel.findChild<QComboBox*>("chartStyle");
        QVERIFY(chart && x && y && table && style);
        panel.loadText("Selection", "trial,seconds,bytes\none,0.8,512\ntwo,1.4,2048\n");
        QTRY_COMPARE_WITH_TIMEOUT(chart->series().points.size(), 2, kTimeoutMs);
        QCOMPARE(chart->series().points[0].label, "one");
        QCOMPARE(chart->series().points[1].y, 1.4);
        QCOMPARE(x->count(), 4);
        QCOMPARE(y->count(), 2);
        x->setCurrentIndex(x->findText("seconds"));
        y->setCurrentIndex(y->findText("bytes"));
        QTRY_COMPARE_WITH_TIMEOUT(chart->series().yName, "bytes", kTimeoutMs);
        QCOMPARE(chart->series().points[1].x, 1.4);
        QCOMPARE(chart->series().points[1].y, 2048.0);
        style->setCurrentIndex(style->findData(static_cast<int>(je::ChartView::Kind::Scatter)));
        QCOMPARE(chart->kind(), je::ChartView::Kind::Scatter);
        chart->pointActivated(2);
        QCOMPARE(panel.findChild<QStackedWidget*>()->currentWidget(), table);
        QCOMPARE(table->currentIndex().row(), 1);
        QCOMPARE(table->model()->index(1, 2).data().toDouble(), 2048.0);
        panel.clear();
        QCOMPARE(table->model()->rowCount(), 0);
        QVERIFY(chart->series().points.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(je::BackgroundTasks::instance().active().isEmpty(), kTimeoutMs);
    }

    void cancelAndReplacePendingData() {
        je::ChartPanel panel;
        auto* chart = panel.findChild<je::ChartView*>();
        auto* message = panel.findChild<QLabel*>("chartMessage");
        QVERIFY(chart && message);
        auto& tasks = je::BackgroundTasks::instance();
        panel.loadText("First", QString("1,4\n").repeated(je::kMaxChartRows));
        QCOMPARE(tasks.active().size(), 1);
        tasks.cancel(tasks.active().first().id);
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
        QVERIFY(chart->series().points.isEmpty());
        QVERIFY(message->text().contains("cancel", Qt::CaseInsensitive));
        panel.loadText("Old", QString("1,4\n").repeated(je::kMaxChartRows));
        panel.loadText("New", "score\n123\n");
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
        QCOMPARE(chart->series().points.size(), 1);
        QCOMPARE(chart->series().points.first().y, 123.0);
        panel.loadText("Invalid", "a,b\n1,2,3");
        QTRY_VERIFY_WITH_TIMEOUT(tasks.active().isEmpty(), kTimeoutMs);
        QVERIFY(chart->series().points.isEmpty());
        QVERIFY(message->text().contains('2'));
    }

    void openTsvAndExportPng() {
        QTemporaryDir dir;
        QFile file(dir.filePath("data.tsv"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("week\tamount\n1\t-2\n2\t5\n3\t0\n");
        file.close();
        je::ChartPanel panel;
        auto* chart = panel.findChild<je::ChartView*>();
        QVERIFY(chart);
        panel.loadFile(file.fileName());
        QTRY_COMPARE_WITH_TIMEOUT(chart->series().total, 3, kTimeoutMs);
        const auto path = dir.filePath("result.png");
        QSignalSpy saved(chart, &je::ChartView::exported);
        chart->savePng(path);
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, kTimeoutMs);
        QCOMPARE(saved.first().first().toString(), "");
        QImage rendered(path);
        QVERIFY(!rendered.isNull());
        QVERIFY(rendered.width() > 800);
        chart->savePng(dir.filePath("missing/fail.png"));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, kTimeoutMs);
        QVERIFY(!saved.last().first().toString().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(je::BackgroundTasks::instance().active().isEmpty(), kTimeoutMs);
    }

    void renderKindsAndExtremeValues() {
        je::ChartView chart;
        chart.resize(600, 210);
        auto series = je::chartSeries(je::parseChartData(u"x,y\n-1e308,0\n0,1\n1e308,-1\n", std::atomic_bool{false}),
                                      0, 1, std::atomic_bool{false});
        chart.setSeries(std::move(series));
        QImage previous;
        using Kind = je::ChartView::Kind;
        for (const auto kind : {Kind::Line, Kind::Bars, Kind::Scatter, Kind::Ranked}) {
            chart.setKind(kind);
            QImage image(chart.size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            chart.render(&image);
            QVERIFY(image != previous);
            previous = std::move(image);
        }
        chart.setSeries(je::chartSeries(je::parseChartData(u"value\n5\n5", std::atomic_bool{false}),
                                       -1, 0, std::atomic_bool{false}));
        chart.setKind(Kind::Line);
        chart.render(&previous);
        QVERIFY(!chart.accessibleName().isEmpty());
    }
};

QTEST_MAIN(TestCharts)
#include "test_charts.moc"
