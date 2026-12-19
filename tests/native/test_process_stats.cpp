#include "core/ProcessStats.h"

#include <QCoreApplication>
#include <QProcess>
#include <QtTest>

#include <cstdio>

namespace {

bool startChild(QProcess& child, const QString& mode) {
    child.setProgram(QCoreApplication::applicationFilePath());
    child.setArguments({mode});
    child.start();
    return child.waitForReadyRead(8000) && child.readLine().trimmed() == "ready";
}

int childMain(bool nested) {
    QProcess next;
    if (nested && !startChild(next, "--leaf")) {
        return 2;
    }
    QByteArray resident(8 * 1024 * 1024, 'x');
    std::puts("ready");
    std::fflush(stdout);
    std::getchar();
    if (nested) {
        next.closeWriteChannel();
        if (!next.waitForFinished(5000)) {
            return 3;
        }
    }
    return resident.back() == 'x' ? 0 : 1;
}

}  // namespace

class TestProcessStats : public QObject {
    Q_OBJECT

private slots:
    void usesTheSameDecimalUnitAsTheMemoryBudget() {
        QCOMPARE(je::formatMegabytes(-1), "?");
        QCOMPARE(je::formatMegabytes(300000000), "300 MB");
        QCOMPARE(je::formatMegabytes(91900000), "92 MB");
    }

    void countsDescendantsOnlyWhileTheyAreRunning() {
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
        const auto before = je::sampleMemory();
        QVERIFY(before.editor > 0);
        QVERIFY(before.includesChildren);
        QProcess child;
        QVERIFY(startChild(child, "--parent"));
        QElapsedTimer elapsed;
        elapsed.start();
        const auto busy = je::sampleMemory();
        qInfo() << "Sample time (us)" << elapsed.nsecsElapsed() / 1000;
        child.closeWriteChannel();
        QVERIFY(child.waitForFinished(5000));
        QCOMPARE(child.exitCode(), 0);
        QVERIFY(busy.children >= before.children + 2);
        QVERIFY(busy.childBytes >= before.childBytes + 16 * 1024 * 1024);
        QCOMPARE(busy.total(), busy.editor + busy.childBytes);
        const auto after = je::sampleMemory();
        QCOMPARE(after.children, before.children);
#else
        QVERIFY(!je::sampleMemory().includesChildren);
#endif
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.contains("--parent") || arguments.contains("--leaf")) {
        return childMain(arguments.contains("--parent"));
    }
    TestProcessStats tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "test_process_stats.moc"
