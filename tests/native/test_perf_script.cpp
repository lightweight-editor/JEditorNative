#include "core/PerfScript.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/PerfRunner.h"

#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class TestPerfScript : public QObject {
    Q_OBJECT

private slots:
    void parsesStepsAndReportsBadLines() {
        const auto script = je::parsePerfScript("# warm up\n"
                                                "%openFile src/main.py 12\n"
                                                "%goto 3 5\n"
                                                "%type print(1)\n"
                                                "%action Reformat Code\n"
                                                "%wait 100\n"
                                                "%waitForBackground\n"
                                                "%jump 1\n"
                                                "%goto x\n"
                                                "plain text\n"
                                                "%wait 99999999\n");
        QCOMPARE(script.steps.size(), 6);
        QCOMPARE(script.steps.at(0).text, QString("src/main.py"));
        QCOMPARE(script.steps.at(0).first, 12);
        QCOMPARE(script.steps.at(1).second, 5);
        QCOMPARE(script.steps.at(3).text, QString("Reformat Code"));
        QCOMPARE(script.steps.at(5).first, 60000);
        QCOMPARE(script.errors.size(), 4);
        QVERIFY(script.errors.first().startsWith("8:"));
        QCOMPARE(je::describePerfStep(script.steps.at(2)), QString("%type print(1)"));
    }

    void runsStepsInTheRealWindow() {
        QTemporaryDir project;
        QFile file(project.filePath("a.py"));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("first = 1\nsecond = 2\n") > 0);
        file.close();
        const QString original = QDir::currentPath();
        const auto restore = qScopeGuard([original] { QDir::setCurrent(original); });
        je::MainWindow window;
        window.openProject(project.path());
        je::CodeEditor* current = nullptr;
        je::PerfRunner real(&window, {[&window, &current](const QString& path) { return current = window.openFile(path); },
                                      [&current] { return current; }, project.path()});
        QSignalSpy done(&real, &je::PerfRunner::finished);
        real.run(je::parsePerfScript("%openFile a.py 2\n%goto 2 1\n%type third = 3\\n\n%action Save\n%waitForBackground 5000\n%action No Such Action\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!done.isEmpty(), 20000);
        const auto results = done.first().first().value<QList<je::PerfResult>>();
        QCOMPARE(results.size(), 6);
        for (int i = 0; i < 5; ++i) {
            QVERIFY2(results.at(i).problem.isEmpty(), qPrintable(results.at(i).step + ": " + results.at(i).problem));
            QVERIFY(results.at(i).memoryBytes > 0);
        }
        QVERIFY(!results.last().problem.isEmpty());
        QVERIFY(current->toPlainText().contains("third = 3"));
        QVERIFY(je::PerfRunner::report(results).contains("%type third = 3"));
    }
};

QTEST_MAIN(TestPerfScript)
#include "test_perf_script.moc"
