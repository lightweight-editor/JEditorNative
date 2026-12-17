#include "core/PluginMarketplace.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {

void writeFile(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

bool git(const QString& program, const QStringList& arguments) {
    QProcess process;
    process.start(program, arguments);
    return process.waitForFinished(60000) && process.exitCode() == 0;
}

}  // namespace

class TestPluginMarketplace : public QObject {
    Q_OBJECT

private slots:
    void theIndexIsReadAndUnsafePathsSkipped() {
        QString error;
        const auto entries = je::parseMarketplaceIndex(R"j({"formatVersion": 2, "plugins": [
            {"id": "docker", "name": "Docker", "version": "1.0.0", "path": "plugins/docker", "tags": ["deployment"]},
            {"id": "evil", "path": "../outside"}, {"id": "abs", "path": "C:/x"}, {"path": "plugins/noid"}]})j", &error);
        QVERIFY(entries.has_value());
        QCOMPARE(entries->size(), 1);
        QCOMPARE(entries->first().tags, QStringList{"deployment"});
        QVERIFY(!je::parseMarketplaceIndex("[]", &error).has_value());
    }

    void versionsCompareNumerically() {
        QVERIFY(je::compareVersions("1.2.10", "1.2.9") > 0);
        QVERIFY(je::compareVersions("1.0", "1.0.0") == 0);
        QVERIFY(je::compareVersions("2.0.0-beta", "2.0.0") < 0);
        QVERIFY(je::compareVersions("", "0.1") < 0);
    }

    void installingReplacesAndValidates() {
        QTemporaryDir dir;
        const QString source = dir.filePath("repo/plugins/docker");
        writeFile(source + "/plugin.json", R"({"id": "docker", "version": "1.0.0"})");
        writeFile(source + "/schemas/compose.json", "{}");
        const QString plugins = dir.filePath("config/plugins");
        QString error;
        QVERIFY2(je::installPluginFolder(source, plugins, "docker", &error), qPrintable(error));
        QVERIFY(QFile::exists(plugins + "/docker/schemas/compose.json"));
        writeFile(source + "/plugin.json", R"({"id": "docker", "version": "1.1.0"})");
        QFile::remove(source + "/schemas/compose.json");
        QVERIFY(je::installPluginFolder(source, plugins, "docker", &error));
        QVERIFY(!QFile::exists(plugins + "/docker/schemas/compose.json"));
        QVERIFY(!je::installPluginFolder(source, plugins, "other", &error));
        QVERIFY(QFile::exists(plugins + "/docker/plugin.json"));
        QVERIFY(je::removeInstalledPlugin(plugins, "docker", &error));
        QVERIFY(!QDir(plugins + "/docker").exists());
        QVERIFY(!je::removeInstalledPlugin(plugins, "../x", &error));
    }

    void aLocalRepositoryIsClonedAndThenUpdated() {
        const QString program = QStandardPaths::findExecutable("git");
        if (program.isEmpty()) {
            QSKIP("git is not on PATH");
        }
        QTemporaryDir dir;
        const QString work = dir.filePath("work");
        writeFile(work + "/index.json", R"({"plugins": [{"id": "a", "path": "plugins/a", "version": "1.0.0"}]})");
        writeFile(work + "/plugins/a/plugin.json", R"({"id": "a"})");
        QVERIFY(git(program, {"-C", work, "init", "-q"}));
        QVERIFY(git(program, {"-C", work, "-c", "user.name=t", "-c", "user.email=t@example.com", "add", "."}));
        QVERIFY(git(program, {"-C", work, "-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-q", "-m", "one"}));
        const QString bare = dir.filePath("repo.git");
        QVERIFY(git(program, {"clone", "-q", "--bare", work, bare}));
        const QString url = QUrl::fromLocalFile(bare).toString();
        const QString cache = dir.filePath("cache");
        je::PluginRepositorySync sync;
        QSignalSpy done(&sync, &je::PluginRepositorySync::finished);
        sync.sync(program, url, cache);
        QVERIFY(done.wait(60000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(QFile::exists(cache + "/plugins/a/plugin.json"));
        // 倉庫多了第二個外掛：更新只抓新的那一層 / The repository gains a second plugin: an update fetches it.
        writeFile(work + "/plugins/b/plugin.json", R"({"id": "b"})");
        QVERIFY(git(program, {"-C", work, "add", "."}));
        QVERIFY(git(program, {"-C", work, "-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-q", "-m", "two"}));
        QVERIFY(git(program, {"-C", work, "push", "-q", bare, "HEAD"}));
        sync.sync(program, url, cache);
        QVERIFY(done.wait(60000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(QFile::exists(cache + "/plugins/b/plugin.json"));
        sync.sync(program, QUrl::fromLocalFile(dir.filePath("missing.git")).toString(), cache);
        QVERIFY(done.wait(60000));
        QVERIFY(!done.last().at(0).toBool());
    }
};

QTEST_GUILESS_MAIN(TestPluginMarketplace)
#include "test_plugin_marketplace.moc"
