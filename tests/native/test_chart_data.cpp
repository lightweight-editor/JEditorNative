#include "core/ChartData.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

const std::atomic_bool kContinue{false};
using Error = je::ChartTable::Error;

}  // namespace

class TestChartData : public QObject {
    Q_OBJECT

private slots:
    void quotedCsvAndCategories() {
        const auto table = je::parseChartData(u"\ufeffPlace,\"Time, s\",Count\r\n"
                                             u"\"Tokyo, JP\",0.2,3\r\n"
                                             u"\"a\"\"b\nc\",-1.5e2,6\r\n\r\n", kContinue);
        QCOMPARE(table.error, Error::None);
        QCOMPARE(table.rows, 2);
        QCOMPARE(table.columns.size(), 3);
        QCOMPARE(table.columns[1].name, "Time, s");
        QCOMPARE(table.columns[0].labels[1], "a\"b c");
        QVERIFY(!table.columns[0].numeric());
        QCOMPARE(table.columns[1].values[1], -150.0);
        QCOMPARE(table.defaultX, 0);
        QCOMPARE(table.defaultY, 1);
        const auto series = je::chartSeries(table, 0, 1, kContinue);
        QCOMPARE(series.xName, "Place");
        QCOMPARE(series.yName, "Time, s");
        QCOMPARE(series.points[0].label, "Tokyo, JP");
        QCOMPARE(series.points[1].y, -150.0);
        QVERIFY(series.categorical);
    }

    void numericTsvAndMissingValues() {
        const auto table = je::parseChartData(u"0\t-4\n2\t\n3\t1.25\n4\t8\n", kContinue);
        QCOMPARE(table.error, Error::None);
        QCOMPARE(table.rows, 4);
        QCOMPARE(table.defaultX, 0);
        QCOMPARE(table.defaultY, 1);
        const auto series = je::chartSeries(table, 0, 1, kContinue);
        QVERIFY(!series.categorical);
        QCOMPARE(series.points.size(), 3);
        QCOMPARE(series.points[1].row, 3);
        QCOMPARE(series.points[1].x, 3.0);
        QCOMPARE(series.points[1].y, 1.25);
        QVERIFY(series.points[1].gap);
        QVERIFY(!series.points[2].gap);
        QCOMPARE(series.missing, 1);
        QCOMPARE(je::chartSeries(table, 1, 0, kContinue).points[1].x, 1.25);
    }

    void oneColumnUsesRowNumbers() {
        const auto table = je::parseChartData(u"duration\n0.1\n0.2\n0.3", kContinue);
        QCOMPARE(table.error, Error::None);
        QCOMPARE(table.defaultX, -1);
        QCOMPARE(table.defaultY, 0);
        const auto series = je::chartSeries(table, -1, 0, kContinue);
        QCOMPARE(series.points.last().x, 3.0);
        QCOMPARE(series.total, 3);
        QVERIFY(je::chartSeries(table, 1, 0, kContinue).points.isEmpty());
        QVERIFY(je::chartSeries(table, 0, -1, kContinue).points.isEmpty());
    }

    void rejectMalformedData() {
        const auto error = [](QStringView input) { return je::parseChartData(input, kContinue).error; };
        QCOMPARE(error(u"    \n\n"), Error::NoNumbers);
        QCOMPARE(error(u"x,y\nfoo,bar\n"), Error::NoNumbers);
        QCOMPARE(error(u"x\nnan\ninf\n1e999\n"), Error::NoNumbers);
        QCOMPARE(error(u"x,y\n1,\"abc"), Error::InvalidQuote);
        QCOMPARE(error(u"x,y\n1,\"abc\"1\n"), Error::InvalidQuote);
        QCOMPARE(error(u"a,b\nx\"yz,9\n"), Error::InvalidQuote);
        QCOMPARE(error(u"a,b\n1,2\n3\n"), Error::InvalidWidth);
        QCOMPARE(error(QString(je::kMaxChartColumns, u',') + "1\n"), Error::TooLarge);
        QCOMPARE(error(QString("1\n").repeated(je::kMaxChartRows + 1)), Error::TooLarge);
        QCOMPARE(error(QString(je::kMaxChartBytes + 1, u'1')), Error::TooLarge);
        QCOMPARE(je::parseChartData(u"a,b\n1,2", std::atomic_bool{true}).error, Error::Cancelled);
    }

    void boundedSamplingKeepsExtremesEndpointsAndOrder() {
        QString text = "x,y\n";
        for (int i = 0; i < je::kMaxChartRows; ++i) {
            const int x = i == 334 ? 90001 : i;
            const int y = i == 333 ? -90001 : i;
            text.append(QString::number(x) + u',' + QString::number(y) + u'\n');
        }
        const auto table = je::parseChartData(text, kContinue);
        QCOMPARE(table.error, Error::None);
        const auto series = je::chartSeries(table, 0, 1, kContinue);
        QCOMPARE(series.total, je::kMaxChartRows);
        QVERIFY(series.points.size() <= je::kMaxChartPoints);
        QCOMPARE(series.points.first().row, 1);
        QCOMPARE(series.points.last().row, je::kMaxChartRows);
        int previous = 0;
        bool xPeak = false;
        bool yPeak = false;
        for (const auto& point : series.points) {
            QVERIFY(point.row > previous);
            previous = point.row;
            xPeak |= point.x == 90001;
            yPeak |= point.y == -90001;
        }
        QVERIFY(xPeak && yPeak);
        QVERIFY(je::chartSeries(table, 0, 1, std::atomic_bool{true}).points.isEmpty());
    }

    void readOnlyBoundedUtf8Files() {
        QTemporaryDir dir;
        QFile file(dir.filePath("檔案.csv"));
        const auto read = [&] { return je::readChartData(file.fileName(), kContinue); };
        QCOMPARE(read().error, Error::CannotRead);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("\xef\xbb\xbfname,value\nabc,2");
        file.close();
        QCOMPARE(read().error, Error::None);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x,y\n1,\xff");
        file.close();
        QCOMPARE(read().error, Error::InvalidUtf8);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(je::kMaxChartBytes + 1));
        file.close();
        QCOMPARE(read().error, Error::TooLarge);
        QCOMPARE(je::readChartData(file.fileName(), std::atomic_bool{true}).error, Error::Cancelled);
    }
};

QTEST_GUILESS_MAIN(TestChartData)
#include "test_chart_data.moc"
