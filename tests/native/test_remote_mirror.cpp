#include "core/RemoteMirror.h"
#include "RemoteCliFixture.h"

#include <QtTest>

#include <numeric>

namespace {

QByteArray bytesOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeFile(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray hashOf(const QByteArray& data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

}  // namespace

class TestRemoteMirror : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(clients_.install());
    }

    void plansDownloadsRemovalsAndBatches() {
        je::MirrorManifest manifest{{"same.py", {"3:1", "h"}}, {"gone.py", {"1:1", "h"}}};
        const QList<je::RemoteEntry> remote{{"same.py", false, 3, 1}, {"new.py", false, 5, 2}, {"big.bin", false, je::RemoteRequest::kMaxBytes + 1, 1}};
        const auto plan = je::planMirror(remote, false, manifest);
        QCOMPARE(plan.downloads, QStringList{"new.py"});
        QCOMPARE(plan.removals, QStringList{"gone.py"});
        QCOMPARE(plan.oversized, 1);
        QVERIFY(je::planMirror(remote, true, manifest).removals.isEmpty());
        QCOMPARE(je::readMirrorManifest(je::writeMirrorManifest(manifest)), manifest);
        QVERIFY(je::readMirrorManifest(R"({"files":{"../x":{"remote":"1:1","hash":"h"}}})").isEmpty());

        QStringList many;
        QHash<QString, qint64> sizes;
        for (int i = 0; i < 450; ++i) {
            many.append(QStringLiteral("f%1.py").arg(i));
            sizes.insert(many.last(), i < 10 ? 3 * 1024 * 1024 : 10);
        }
        const auto batches = je::mirrorBatches(many, sizes);
        for (const auto& batch : batches) {
            qint64 bytes = 0;
            for (const auto& path : batch) {
                bytes += sizes.value(path);
            }
            QVERIFY(batch.size() <= je::RemoteRequest::kMaxFetchFiles && bytes <= je::RemoteRequest::kMaxFetchBytes);
        }
        QCOMPARE(std::accumulate(batches.cbegin(), batches.cend(), qsizetype(0), [](qsizetype n, const QStringList& b) { return n + b.size(); }), 450);
    }

    void syncsKeepsLocalEditsAndRemovesUnchangedFiles() {
        QTemporaryDir state;
        const QString root = state.filePath("project");
        QVERIFY(QDir().mkpath(root));
        je::RemoteHost host;
        host.project = QDir::cleanPath(QFileInfo(root).canonicalFilePath());
        host.name = "Remote";
        host.address = "dev@host.example";
        host.root = "/srv/project";
        const QString manifestPath = state.filePath("manifest.json");
        std::atomic_bool cancel = false;

        auto outcome = je::syncRemoteMirror(host, manifestPath, cancel);
        QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
        QCOMPARE(outcome.written, 2);
        QCOMPARE(bytesOf(root + "/src/app.py"), QByteArray("print('app')\n"));
        QCOMPARE(bytesOf(root + "/module.py"), remote_fixture::content());

        // 沒有變化就不下載 / Nothing changed, nothing is downloaded.
        const auto before = clients_.actions();
        outcome = je::syncRemoteMirror(host, manifestPath, cancel);
        QCOMPARE(outcome.written + outcome.unchanged, 0);
        QCOMPARE(clients_.actions().mid(before.size()), QByteArray("tree\n"));

        // 遠端時間改變：本機改過的保留並回報，沒改過的照遠端 / The remote stamp changed: a local edit is kept and reported.
        QVERIFY(writeFile(root + "/module.py", "local edit"));
        qputenv("JEDITOR_REMOTE_STAMP", "7");
        outcome = je::syncRemoteMirror(host, manifestPath, cancel);
        qunsetenv("JEDITOR_REMOTE_STAMP");
        QCOMPARE(outcome.conflicts, QStringList{"module.py"});
        QCOMPARE(outcome.unchanged, 1);
        QCOMPARE(bytesOf(root + "/module.py"), QByteArray("local edit"));

        // 遠端刪掉的檔案：本機沒改才刪 / Deleted remotely: removed locally only when unchanged.
        auto manifest = je::readMirrorManifest(bytesOf(manifestPath));
        QVERIFY(writeFile(root + "/old.py", "old"));
        QVERIFY(writeFile(root + "/edited.py", "mine"));
        manifest.insert("old.py", {"3:1", hashOf("old")});
        manifest.insert("edited.py", {"3:1", hashOf("theirs")});
        QVERIFY(writeFile(manifestPath, je::writeMirrorManifest(manifest)));
        outcome = je::syncRemoteMirror(host, manifestPath, cancel);
        QCOMPARE(outcome.removed, 1);
        QVERIFY(!QFile::exists(root + "/old.py"));
        QVERIFY(QFile::exists(root + "/edited.py"));
        QVERIFY(outcome.conflicts.contains("edited.py"));
    }

    void rejectsEscapingRemotePaths() {
        QTemporaryDir state;
        je::RemoteHost host;
        host.project = QDir::cleanPath(QFileInfo(state.path()).canonicalFilePath());
        host.name = "Remote";
        host.address = "dev@host.example";
        host.root = "/srv/project";
        std::atomic_bool cancel = false;
        qputenv("JEDITOR_REMOTE_MODE", "escape");
        const auto outcome = je::syncRemoteMirror(host, state.filePath("manifest.json"), cancel);
        qunsetenv("JEDITOR_REMOTE_MODE");
        QVERIFY(!outcome.error.isEmpty());
        QVERIFY(!QFile::exists(QFileInfo(state.path()).absolutePath() + "/module.py"));
    }

private:
    remote_fixture::Clients clients_;
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (remote_fixture::isClient()) {
        return remote_fixture::clientMain();
    }
    TestRemoteMirror test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_remote_mirror.moc"
