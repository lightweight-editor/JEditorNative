#include "core/GitWorker.h"
#include "core/ProcessTree.h"

#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QtConcurrentRun>
#include <QtTest>

namespace {

// 父程序啟動一個每 50 毫秒寫一次檔的子程序，印出 ready 後就等著；子程序活著檔案就會一直變大
// The parent starts a child that appends to a file every 50 ms, prints ready and waits; while the child lives the
// file keeps growing.
constexpr char kParentScript[] =
    "import subprocess, sys, time\n"
    "child = \"import sys, time\\nwhile True:\\n    open(sys.argv[1], 'a').write('x')\\n    time.sleep(0.05)\\n\"\n"
    "subprocess.Popen([sys.executable, '-c', child, sys.argv[1]])\n"
    "print('ready', flush=True)\n"
    "time.sleep(60)\n";

constexpr int kStartTimeoutMs = 20000;
constexpr int kSettleMs = 600;

qint64 fileSize(const QString& path) {
    return QFileInfo(path).size();
}

}  // namespace

class TestProcessTree : public QObject {
    Q_OBJECT

private slots:
    void stoppingGitStopsTheWorkerBehindTheLauncher_data() {
        QTest::addColumn<bool>("oversize");
        QTest::newRow("cancelled read") << false;
        QTest::newRow("excess output") << true;
    }

    void stoppingGitStopsTheWorkerBehindTheLauncher() {
        QFETCH(bool, oversize);
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        // 模擬轉交工作的 Git 啟動器。就算取消失敗，子程序也會自行停止。
        // Model a Git launcher which delegates the work. Even on failure the child exits on its own.
        const QString launcher = QStringLiteral("import subprocess, sys\nsubprocess.run([sys.executable, '-c', sys.argv[1]])");
        const QString child = QStringLiteral("import time\nopen('index', 'ab').write(b'x')\nprint('ok', flush=True)\n"
                                             "for n in range(40):\n    time.sleep(.05)\n    open('index', 'ab').write(b'x')");
        const auto index = folder.filePath("index");
        je::GitContext git{python, folder.path(), {}, QProcessEnvironment::systemEnvironment(), std::make_shared<std::atomic_bool>()};
        git.environment.insert("GIT_OPTIONAL_LOCKS", oversize ? "1" : "0");
        const auto running = QtConcurrent::run([=] {
            const QStringList args{"-c", launcher, child};
            return oversize ? je::runGitWorker(git, args, {}, 1) : je::runGitWorker(git, args);
        });
        const bool started = QTest::qWaitFor([&] { return fileSize(index) > 0; }, kStartTimeoutMs);
        if (!oversize) {
            git.cancelled->store(true);
        }
        const auto result = running.result();
        QVERIFY(started);
        QVERIFY(!result.ok);
        QVERIFY2(result.error.contains(oversize ? "too large" : "cancelled"), qPrintable(result.error));
        const auto atStop = fileSize(index);
        QTest::qWait(kSettleMs);
        const auto after = fileSize(index);
        if (after != atStop) {
            QTest::qWait(2000);
        }
        QCOMPARE(after, atStop);
    }

    void stopEndsTheChildProcessesToo() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir dir;
        const QString marker = dir.filePath("child.txt");
        QProcess parent;
        je::ProcessTree tree;
        je::ProcessTree::prepare(parent);
        parent.start(python, {"-c", QString::fromLatin1(kParentScript), marker});
        QVERIFY(parent.waitForStarted());
        tree.attach(parent);
        QVERIFY(parent.waitForReadyRead(kStartTimeoutMs));
        QTRY_VERIFY_WITH_TIMEOUT(fileSize(marker) > 0, kStartTimeoutMs);
        tree.kill(parent);
        QVERIFY(parent.waitForFinished());
        QTest::qWait(kSettleMs);
        const qint64 settled = fileSize(marker);
        QTest::qWait(kSettleMs);
        QCOMPARE(fileSize(marker), settled);
    }
};

QTEST_MAIN(TestProcessTree)
#include "test_process_tree.moc"
