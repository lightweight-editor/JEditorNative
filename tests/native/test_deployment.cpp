#include "core/Deployment.h"
#include "ui/DeploymentQueue.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QtTest>

namespace {

void write(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

je::RemoteHost host(const QString& project, je::RemoteHost::Kind kind = je::RemoteHost::Kind::Ssh) {
    je::RemoteHost result;
    result.kind = kind;
    result.name = "staging";
    result.address = kind == je::RemoteHost::Kind::Ssh ? "deploy@example.invalid" : "no-such-container-for-tests";
    result.project = QDir::cleanPath(project);
    result.root = "/srv/app";
    return result;
}

}  // namespace

class TestDeployment : public QObject {
    Q_OBJECT

private slots:
    void planUploadsOnlyChangedPortableFiles() {
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "print(1)\n");
        write(dir.filePath("pkg/util.py"), "x = 1\n");
        write(dir.filePath(".env"), "SECRET=1\n");
        write(dir.filePath("big.bin"), QByteArray(je::RemoteRequest::kMaxBytes + 1, 'x'));
        const auto target = host(dir.path());
        QVERIFY(target.valid());
        const QStringList files{"app.py", "pkg/util.py", ".env", "big.bin", "missing.py"};
        std::atomic_bool cancel = false;
        const auto first = je::planDeployment(target, files, {}, cancel);
        QCOMPARE(first.files, QStringList({"app.py", "pkg/util.py"}));
        QCOMPARE(first.skipped, 3);
        QHash<QString, QString> record{{"app.py", first.stamps.value("app.py")}};
        const auto second = je::planDeployment(target, files, je::readDeploymentRecord(je::writeDeploymentRecord(record)), cancel);
        QCOMPARE(second.files, QStringList{"pkg/util.py"});
        record.insert("../escape.py", "1:1");
        QVERIFY(!je::readDeploymentRecord(je::writeDeploymentRecord(record)).contains("../escape.py"));
        cancel = true;
        QVERIFY(je::planDeployment(target, files, {}, cancel).files.isEmpty());
    }

    void failedUploadsAreReportedAndNeverRecorded() {
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "print(1)\n");
        const auto target = host(dir.path(), je::RemoteHost::Kind::Docker);
        QVERIFY(target.valid());
        std::atomic_bool cancel = false;
        const auto plan = je::planDeployment(target, {"app.py"}, {}, cancel);
        je::DeploymentQueue queue;
        QSignalSpy finished(&queue, &je::DeploymentQueue::finished);
        queue.upload(target, plan);
        QVERIFY(queue.busy());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
        QCOMPARE(finished.first().at(0).toInt(), 0);
        QCOMPARE(finished.first().at(1).toInt(), 1);
        QVERIFY(finished.first().at(2).toString().startsWith("app.py: "));
        QVERIFY(je::DeploymentQueue::record(target).isEmpty());
        queue.upload(target, plan);
        queue.cancel();
        QCOMPARE(finished.size(), 2);
        QVERIFY(!queue.busy());
    }

    void menuExplainsMissingHosts() {
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "print(1)\n");
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        QAction* upload = nullptr;
        for (auto* action : window.findChildren<QAction*>()) {
            upload = action->text() == "Upload Changed Files…" ? action : upload;
        }
        QVERIFY(upload);
        upload->trigger();
        QTRY_VERIFY(window.statusBar()->currentMessage().contains("Remote Interpreters")
                    || window.statusBar()->currentMessage().contains("project index"));
    }
};

QTEST_MAIN(TestDeployment)
#include "test_deployment.moc"
