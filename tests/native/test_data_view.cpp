// 資料檢視（View as DataFrame / View as Array）：協定解析、上限、格式、熱度圖、分頁載入的表格，
// 以及真正的直譯器經由主控台通道與除錯器運算式回答的資料視窗。
// The Data View (View as DataFrame / View as Array): protocol parsing, limits, formats, the heat map, the
// paged table, and data windows answered by a real interpreter through the console channel and the
// debugger expression.

#include "core/DataView.h"
#include "ui/ConsoleVariablesPanel.h"
#include "ui/DataViewPanel.h"
#include "ui/PythonConsolePage.h"
#include "ui/TerminalWidget.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QProcess>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

#include <algorithm>

namespace {

constexpr int kTimeoutMs = 30000;

QJsonObject column(const QString& name, const QString& dtype, const QString& kind) {
    return {{"name", name}, {"dtype", dtype}, {"kind", kind}};
}

/// rows × 2 的表：第一欄是 0.5 的倍數，第二欄是文字 / A rows × 2 table: halves, then text.
QJsonObject tableWindow(qint64 total, qint64 start, qint64 count, bool header) {
    QJsonArray index;
    QJsonArray data;
    for (qint64 row = start; row < std::min(start + count, total); ++row) {
        index.append(QString::number(row));
        data.append(QJsonArray{static_cast<double>(row) / 2.0, QStringLiteral("r%1").arg(row)});
    }
    QJsonObject object{{"protocol", 1}, {"kind", "DataFrame"}, {"type", "DataFrame"}, {"shape", QJsonArray{total, 2}},
                       {"dims", QJsonArray{total, 2}}, {"slice", QJsonArray{}}, {"rowStart", start}, {"columnStart", 0},
                       {"index", index}, {"data", data}};
    if (header) {
        QJsonObject number = column("a", "float64", "f");
        number.insert("min", 0.0);
        number.insert("max", static_cast<double>(total - 1) / 2.0);
        object.insert("columns", QJsonArray{number, column("b", "object", "O")});
    }
    return object;
}

QByteArray toJson(const QJsonObject& object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

bool writeFile(const QString& path, const QByteArray& data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QString testPython() {
    const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
    return QFileInfo(python).isFile() ? python : QString();
}

/// 假的來源：立刻用 tableWindow 回答，並記下每個要求 / A fake source answering at once from tableWindow and
/// recording every request.
je::DataViewPage::Source fakeSource(qint64 total, QList<je::DataRequest>* requests) {
    je::DataViewPage::Source source;
    source.title = QStringLiteral("frame");
    source.fetch = [total, requests](const je::DataRequest& request, QObject*, je::DataViewPage::Handler handler) {
        requests->append(request);
        handler(*je::parseDataWindow(toJson(tableWindow(total, request.rowStart, request.rowCount, request.header))));
    };
    return source;
}

}  // namespace

class TestDataView : public QObject {
    Q_OBJECT

private slots:
    void windowsAreParsed() {
        const std::optional<je::DataWindow> window = je::parseDataWindow(toJson(tableWindow(250, 0, 3, true)));
        QVERIFY(window.has_value());
        QCOMPARE(window->rowCount, 250);
        QCOMPARE(window->columnCount, 2);
        QVERIFY(window->hasColumns);
        QCOMPARE(window->columns.size(), 2);
        QCOMPARE(window->columns.at(0).kind, QChar(u'f'));
        QVERIFY(window->columns.at(0).hasRange && window->columns.at(0).isNumeric());
        QVERIFY(!window->columns.at(1).hasRange && !window->columns.at(1).isNumeric());
        QCOMPARE(window->index, (QStringList{"0", "1", "2"}));
        QVERIFY(window->rows.at(1).at(0).isNumber);
        QCOMPARE(window->rows.at(1).at(0).number, 0.5);
        QCOMPARE(window->rows.at(1).at(1).text, QStringLiteral("r1"));
        const std::optional<je::DataWindow> rows = je::parseDataWindow(toJson(tableWindow(250, 100, 2, false)));
        QVERIFY(rows.has_value() && !rows->hasColumns);
        QCOMPARE(rows->rowStart, 100);
    }

    void errorsAndMalformedWindows() {
        const std::optional<je::DataWindow> error =
            je::parseDataWindow(R"({"protocol":1,"id":4,"error":"TypeError: int cannot be shown as a table"})");
        QVERIFY(error.has_value());
        QCOMPARE(error->id, 4);
        QVERIFY(error->error.startsWith("TypeError"));
        QJsonObject wrongProtocol = tableWindow(5, 0, 5, true);
        wrongProtocol.insert("protocol", 2);
        QJsonObject mismatched = tableWindow(5, 0, 5, true);
        mismatched.insert("index", QJsonArray{"0"});
        QJsonObject negative = tableWindow(5, 0, 5, true);
        negative.insert("shape", QJsonArray{-1, 2});
        for (const QJsonObject& bad : {wrongProtocol, mismatched, negative}) {
            QVERIFY(!je::parseDataWindow(toJson(bad)).has_value());
        }
        QVERIFY(!je::parseDataWindow("{broken").has_value());
        QJsonObject longText = tableWindow(1, 0, 1, false);
        // 只有一個元素的 QJsonArray{QJsonArray{…}} 會變成複製而不是巢狀，所以逐列加入
        // QJsonArray{QJsonArray{…}} with one element copies instead of nesting, so the row is appended.
        QJsonArray rows;
        rows.append(QJsonArray{QString(5000, u'x'), QJsonValue()});
        longText.insert("data", rows);
        const std::optional<je::DataWindow> clipped = je::parseDataWindow(toJson(longText));
        QVERIFY(clipped.has_value());
        QVERIFY(clipped->rows.at(0).at(0).text.size() <= 1000);
        QVERIFY(clipped->rows.at(0).at(1).text.isEmpty() && !clipped->rows.at(0).at(1).isNumber);
    }

    void requestsCarryTheWindowAndPath() {
        const je::DataRequest request{100, 100, 0, 50, {2, 1}, true, 30000};
        const QJsonObject object =
            QJsonDocument::fromJson(je::consoleDataRequest(9, je::ConsoleVariablePath{"cube", {3}}, request)).object();
        QCOMPARE(object.value("id").toInteger(), 9);
        QCOMPARE(object.value("kind").toString(), QStringLiteral("data"));
        QCOMPARE(object.value("path").toArray(), (QJsonArray{"cube", 3}));
        QCOMPARE(object.value("rows").toArray(), (QJsonArray{100, 100}));
        QCOMPARE(object.value("columns").toArray(), (QJsonArray{0, 50}));
        QCOMPARE(object.value("slice").toArray(), (QJsonArray{2, 1}));
        QVERIFY(object.value("header").toBool());
        QCOMPARE(object.value("maxChars").toInteger(), 30000);
        QVERIFY(!je::dataRequestObject(je::DataRequest{}).contains("maxChars"));
    }

    void theChannelYieldsDataAnswersAndDeletesThem() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QJsonObject answer = tableWindow(3, 0, 3, true);
        answer.insert("id", 12);
        QVERIFY(writeFile(folder.filePath("data-12.json"), toJson(answer)));
        QVERIFY(writeFile(folder.filePath("data-x.json"), toJson(answer)));
        QVERIFY(writeFile(folder.filePath(".data-13.json.tmp"), toJson(answer)));
        QVERIFY(writeFile(folder.filePath("snapshot-1.json"), "{}"));
        const QList<je::DataWindow> answers = je::readDataAnswers(folder.path());
        QCOMPARE(answers.size(), 1);
        QCOMPARE(answers.first().id, 12);
        QVERIFY(!QFileInfo::exists(folder.filePath("data-12.json")));
        for (const char* kept : {"data-x.json", ".data-13.json.tmp", "snapshot-1.json"}) {
            QVERIFY(QFileInfo::exists(folder.filePath(QLatin1String(kept))));
        }
    }

    void pythonStringLiteralsRoundTrip() {
        const QString text = QStringLiteral("{\"a\":\"it's \\\\ \u00e9\u4e2d\"}\n\t") + QString::fromUcs4(U"\U0001F600", 1);
        const QString literal = je::pythonStringLiteral(text);
        QVERIFY(literal.startsWith(u'\'') && literal.endsWith(u'\''));
        for (const QChar c : literal) {
            QVERIFY(c.unicode() >= 0x20 && c.unicode() < 0x7f);
        }
        const std::optional<QString> parsed = je::parsePythonStringLiteral(literal);
        QVERIFY(parsed.has_value());
        QCOMPARE(*parsed, text);
        QCOMPARE(je::parsePythonStringLiteral(QStringLiteral("\"it's\"")).value_or(QString()), QStringLiteral("it's"));
        QVERIFY(je::parsePythonStringLiteral(QStringLiteral("''")).value_or(QStringLiteral("?")).isEmpty());
        // 除錯器把過長的字串截成 '前段'...'後段' / A debugger cuts an overlong string into 'head'...'tail'.
        for (const char* bad : {"'abc'...'xyz'", "'open", "x", "'\\q'", "'\\x4'"}) {
            QVERIFY2(!je::parsePythonStringLiteral(QLatin1String(bad)).has_value(), bad);
        }
    }

    void numberFormatsAreParsedSafely() {
        const std::optional<je::NumberFormat> fixed = je::parseNumberFormat("%.3f");
        QVERIFY(fixed.has_value());
        QCOMPARE(fixed->type, 'f');
        QCOMPARE(fixed->precision, 3);
        const std::optional<je::NumberFormat> percent = je::parseNumberFormat("x=%.1e%%");
        QVERIFY(percent.has_value());
        QCOMPARE(percent->prefix, QStringLiteral("x="));
        QCOMPARE(percent->suffix, QStringLiteral("%"));
        for (const char* bad : {"", "%", "%q", "%.3f %.2f", "%.99f", "%s", "%n", "%.3"}) {
            QVERIFY2(!je::parseNumberFormat(QLatin1String(bad)).has_value(), bad);
        }
    }

    void cellsAreFormattedLikePython() {
        const je::DataColumn floats{"a", "float64", u'f'};
        const je::DataColumn integers{"n", "int64", u'i'};
        const je::DataColumn objects{"o", "object", u'O'};
        const auto number = [](double value) { return je::DataCell{{}, value, true}; };
        QCOMPARE(je::formatDataCell(number(1.0), floats, std::nullopt), QStringLiteral("1.0"));
        QCOMPARE(je::formatDataCell(number(0.1), floats, std::nullopt), QStringLiteral("0.1"));
        QCOMPARE(je::formatDataCell(number(1e20), floats, std::nullopt), QStringLiteral("1e+20"));
        QCOMPARE(je::formatDataCell(number(2.0), integers, std::nullopt), QStringLiteral("2"));
        QCOMPARE(je::formatDataCell(number(3.0), objects, std::nullopt), QStringLiteral("3"));
        QCOMPARE(je::formatDataCell(number(2.5), objects, std::nullopt), QStringLiteral("2.5"));
        QCOMPARE(je::formatDataCell(number(3.14159), floats, je::parseNumberFormat("%.3f")), QStringLiteral("3.142"));
        QCOMPARE(je::formatDataCell(number(1234.5), floats, je::parseNumberFormat("%.2e")), QStringLiteral("1.23e+03"));
        QCOMPARE(je::formatDataCell(number(-2.7), floats, je::parseNumberFormat("%d")), QStringLiteral("-2"));
        // 整數欄不套用浮點數格式 / The float format leaves integer columns alone.
        QCOMPARE(je::formatDataCell(number(7.0), integers, je::parseNumberFormat("%.3f")), QStringLiteral("7"));
        QCOMPARE(je::formatDataCell(je::DataCell{"nan", 0.0, false}, floats, je::parseNumberFormat("%.3f")), QStringLiteral("nan"));
    }

    void theHeatMapScalesWithinTheColumn() {
        je::DataColumn ranged{"a", "float64", u'f', true, 10.0, 20.0};
        const auto number = [](double value) { return je::DataCell{{}, value, true}; };
        QCOMPARE(je::heatFraction(number(15.0), ranged), 0.5);
        QCOMPARE(je::heatFraction(number(30.0), ranged), 1.0);
        QCOMPARE(je::heatFraction(number(0.0), ranged), 0.0);
        QCOMPARE(je::heatFraction(je::DataCell{"x", 0.0, false}, ranged), -1.0);
        ranged.maximum = ranged.minimum;
        QCOMPARE(je::heatFraction(number(10.0), ranged), 0.5);
        QCOMPARE(je::heatFraction(number(1.0), je::DataColumn{"b", "object", u'O', true, 0.0, 1.0}), -1.0);
    }

    void onlyTabularValuesOfferTheAction() {
        QCOMPARE(je::DataViewPanel::actionText("DataFrame", "   a  b"), QStringLiteral("View as DataFrame"));
        QCOMPARE(je::DataViewPanel::actionText("Series", "0  1"), QStringLiteral("View as DataFrame"));
        QCOMPARE(je::DataViewPanel::actionText("ndarray", "array([1, 2])"), QStringLiteral("View as Array"));
        QCOMPARE(je::DataViewPanel::actionText("list", "[[1, 2], [3, 4]]"), QStringLiteral("View as Array"));
        QCOMPARE(je::DataViewPanel::actionText("tuple", "((1, 2),)"), QStringLiteral("View as Array"));
        QVERIFY(je::DataViewPanel::actionText("list", "[1, 2, 3]").isEmpty());
        QVERIFY(je::DataViewPanel::actionText("dict", "{}").isEmpty());
        QVERIFY(je::DataViewPanel::actionText("int", "3").isEmpty());
    }

    void theModelLoadsRowsAsTheyAreNeeded() {
        je::DataTableModel model;
        QSignalSpy needed(&model, &je::DataTableModel::rowsNeeded);
        model.reset(*je::parseDataWindow(toJson(tableWindow(250, 0, 100, true))), 0);
        QCOMPARE(model.rowCount(), 250);
        QCOMPARE(model.columnCount(), 2);
        QCOMPARE(model.headerData(0, Qt::Horizontal).toString(), QStringLiteral("a\nfloat64"));
        QCOMPARE(model.headerData(3, Qt::Vertical).toString(), QStringLiteral("3"));
        QCOMPARE(model.data(model.index(3, 0)).toString(), QStringLiteral("1.5"));
        QVERIFY(!model.data(model.index(150, 0)).isValid());
        QVERIFY(!model.data(model.index(160, 1)).isValid());
        QTRY_COMPARE(needed.size(), 1);
        QCOMPARE(needed.first().first().toLongLong(), 150);
        model.addRows(150, *je::parseDataWindow(toJson(tableWindow(250, 150, 100, false))));
        QCOMPARE(model.data(model.index(160, 1)).toString(), QStringLiteral("r160"));
        QCOMPARE(model.data(model.index(160, 0), Qt::TextAlignmentRole).toInt() & int(Qt::AlignRight), int(Qt::AlignRight));
        QVERIFY(!model.data(model.index(160, 0), Qt::BackgroundRole).isValid());
        model.setBaseColor(QColor(Qt::white));
        model.setColored(true);
        const QColor low = model.data(model.index(0, 0), Qt::BackgroundRole).value<QColor>();
        const QColor high = model.data(model.index(249, 0), Qt::BackgroundRole).value<QColor>();
        QVERIFY(low.isValid() && high.isValid() && low != high);
        QVERIFY(low.blue() > low.red() && high.red() > high.blue());
        QVERIFY(!model.data(model.index(0, 1), Qt::BackgroundRole).isValid());
        model.setNumberFormat(je::parseNumberFormat("%.2f"));
        QCOMPARE(model.data(model.index(3, 0)).toString(), QStringLiteral("1.50"));
    }

    void anEmptyAnswerStopsTheRequests() {
        je::DataTableModel model;
        QSignalSpy needed(&model, &je::DataTableModel::rowsNeeded);
        model.reset(*je::parseDataWindow(toJson(tableWindow(250, 0, 100, true))), 0);
        model.addRows(100, *je::parseDataWindow(toJson(tableWindow(250, 250, 0, false))));
        QVERIFY(!model.data(model.index(200, 0)).isValid());
        QTest::qWait(50);
        QCOMPARE(needed.size(), 0);
    }

    void thePageFetchesTheHeaderThenPages() {
        je::DataViewPage page;
        QList<je::DataRequest> requests;
        page.resize(600, 300);
        page.show();
        page.setSource(fakeSource(1000, &requests));
        QCOMPARE(page.model()->rowCount(), 1000);
        QVERIFY(!requests.isEmpty() && requests.first().header && requests.first().rowStart == 0);
        QCOMPARE(requests.first().columnCount, je::data_view::kConsoleColumns);
        page.table()->scrollToBottom();
        QTRY_VERIFY(std::any_of(requests.cbegin(), requests.cend(), [](const je::DataRequest& request) {
            return !request.header && request.rowStart >= 900;
        }));
        QTRY_VERIFY(page.model()->data(page.model()->index(999, 1)).toString() == QStringLiteral("r999"));
        page.findChild<QLineEdit*>("dataViewFormat")->setText("%.2f");
        QCOMPARE(page.model()->data(page.model()->index(3, 0)).toString(), QStringLiteral("1.50"));
        // 打到一半的格式不合法：保留上一個 / A half-typed, invalid format keeps the previous one.
        page.findChild<QLineEdit*>("dataViewFormat")->setText("%bad");
        QCOMPARE(page.model()->data(page.model()->index(3, 0)).toString(), QStringLiteral("1.50"));
        page.findChild<QLineEdit*>("dataViewFormat")->clear();
    }

    void errorsAreShownOnThePage() {
        je::DataViewPage page;
        je::DataViewPage::Source source;
        source.title = QStringLiteral("x");
        source.fetch = [](const je::DataRequest&, QObject*, je::DataViewPage::Handler handler) {
            handler(je::dataErrorWindow(QStringLiteral("TypeError: no table")));
        };
        page.setSource(source);
        QCOMPARE(page.errorText(), QStringLiteral("TypeError: no table"));
        QCOMPARE(page.model()->rowCount(), 0);
    }

    void thePanelReusesTabsForTheSameSource() {
        QWidget host;
        je::DataViewPanel* panel = je::DataViewPanel::forWindow(&host);
        QVERIFY(panel != nullptr);
        QCOMPARE(je::DataViewPanel::forWindow(&host), panel);
        QList<je::DataRequest> requests;
        je::DataViewPage* first = panel->open(fakeSource(10, &requests));
        QCOMPARE(panel->open(fakeSource(10, &requests)), first);
        je::DataViewPage::Source other = fakeSource(10, &requests);
        other.title = QStringLiteral("other");
        QVERIFY(panel->open(other) != first);
        QCOMPARE(panel->tabs()->count(), 2);
    }

    void doubleClickingATabularVariableAsksForTheDataView() {
        je::ConsoleVariablesPanel variables;
        variables.resize(400, 300);
        variables.show();
        QVERIFY(QTest::qWaitForWindowExposed(&variables));
        variables.showSnapshot(je::ConsoleSnapshot{1, "python", {{"df", "DataFrame", "   a", -1, true}, {"n", "int", "3", -1, false}}, false});
        QSignalSpy asked(&variables, &je::ConsoleVariablesPanel::viewDataRequested);
        QTreeWidget* tree = variables.tree();
        const auto clickTwice = [tree](int row) {
            const QPoint center = tree->visualItemRect(tree->topLevelItem(row)).center();
            QTest::mouseDClick(tree->viewport(), Qt::LeftButton, {}, center);
        };
        clickTwice(1);
        QCOMPARE(asked.size(), 0);
        clickTwice(0);
        QCOMPARE(asked.size(), 1);
        QCOMPARE(asked.first().at(0).value<je::ConsoleVariablePath>(), (je::ConsoleVariablePath{"df", {}}));
        QCOMPARE(asked.first().at(1).toString(), QStringLiteral("df"));
        QVERIFY(!tree->topLevelItem(0)->isExpanded());
    }

    void theDebuggerExpressionRunsInAFreshNamespace() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        const je::DataRequest request{1, 10, 0, je::data_view::kDebuggerColumns, {}, true, je::data_view::kDebuggerChars};
        const QString expression = je::debuggerDataExpression(QStringLiteral("grid"), request);
        // 像除錯器一樣在有區域變數的框架裡 eval，再回傳結果的 repr / Evaluated in a frame with locals, as a
        // debugger does, and the repr of the result returned.
        const QString script = QStringLiteral(
            "import sys\n"
            "def frame():\n"
            "    grid = [[1, 2.5, 'it\\'s'], [3, 4.0, None], [5, 6.0, 'x']]\n"
            "    return eval(sys.stdin.read())\n"
            "result = frame()\n"
            "sys.stdout.write('leaked' if '_jeditor_data_view' in sys.modules else repr(result))\n");
        QProcess process;
        process.start(python, {QStringLiteral("-c"), script});
        QVERIFY(process.waitForStarted(kTimeoutMs));
        process.write(expression.toUtf8());
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(kTimeoutMs));
        const QString output = QString::fromUtf8(process.readAllStandardOutput());
        const std::optional<je::DataWindow> window = je::parseDebuggerDataResult(output);
        QVERIFY2(window.has_value(), qPrintable(output + QString::fromUtf8(process.readAllStandardError())));
        QVERIFY2(window->error.isEmpty(), qPrintable(window->error));
        QCOMPARE(window->rowCount, 3);
        QCOMPARE(window->rowStart, 1);
        QCOMPARE(window->index, (QStringList{"1", "2"}));
        QCOMPARE(window->columns.size(), 3);
        QCOMPARE(window->rows.at(0).at(2).text, QStringLiteral("None"));
    }

    void theConsoleAnswersDataRequests() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::PythonConsolePage page;
        page.setVariablesShown(true);
        page.resize(800, 400);
        page.show();
        page.start(python, QDir::tempPath(), QProcessEnvironment::systemEnvironment());
        page.terminal()->sendText("grid = [[i, i * 1.5] for i in range(300)]\r");
        QTRY_VERIFY_WITH_TIMEOUT(!page.variables()->tree()->findItems("grid", Qt::MatchExactly).isEmpty(), kTimeoutMs);
        page.openDataView(je::ConsoleVariablePath{"grid", {}}, QStringLiteral("grid"));
        auto* panel = page.window()->findChild<je::DataViewPanel*>();
        QVERIFY(panel != nullptr);
        auto* view = qobject_cast<je::DataViewPage*>(panel->tabs()->currentWidget());
        QVERIFY(view != nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(), 300, kTimeoutMs);
        QCOMPARE(view->model()->data(view->model()->index(2, 1)).toString(), QStringLiteral("3.0"));
        // 下一個敘述之後自動重新載入 / The view reloads by itself after the next statement.
        page.terminal()->sendText("grid.append([7, 8.0])\r");
        QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(), 301, kTimeoutMs);
    }
};

QTEST_MAIN(TestDataView)
#include "test_data_view.moc"
