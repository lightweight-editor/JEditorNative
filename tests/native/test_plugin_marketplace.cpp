#include "core/BackgroundTasks.h"
#include "core/LanguageServers.h"
#include "core/PluginFiles.h"
#include "core/PluginMarketplace.h"
#include "core/PluginRegistry.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QScopeGuard>
#include <QSemaphore>
#include <QThreadPool>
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

    void identifiersAndContributionPathsMustStayInTheirFolder() {
        QString error;
        const auto entries = je::parseMarketplaceIndex(R"j({"plugins":[
            {"id":"../escape","path":"plugins/p"},
            {"id":"name:stream","path":"plugins/p"},
            {"id":"safe","path":"plugins/.. /p"},
            {"id":"COM1","path":"plugins/p"},
            {"id":"valid.name-1","path":"plugins/p"}
        ]})j", &error);
        QVERIFY(entries);
        QCOMPARE(entries->size(), 1);
        QCOMPARE(entries->first().id, QString("valid.name-1"));
        QVERIFY(!je::parsePluginManifest(R"({"id":"../escape"})", "c:/p", false, &error));
        const auto plugin = je::parsePluginManifest(
            R"({"id":"safe","translations":[{"file":"../private.json"}],"themes":[{"file":"ok.json"}]})",
            "c:/p", false, &error);
        QVERIFY(plugin);
        QVERIFY(plugin->translations.isEmpty());
        QCOMPARE(plugin->themes.size(), 1);
    }

    void invalidUpdatesAndUnrelatedDirectoriesRetainTheirFiles() {
        QTemporaryDir dir;
        const auto source = dir.filePath("source");
        const auto plugins = dir.filePath("plugins");
        writeFile(source + "/plugin.json", R"({"id":"demo"})");
        writeFile(plugins + "/demo/project.txt", "untouched");
        QString error;
        QVERIFY(!je::installPluginFolder(source, plugins, "demo", &error));
        QVERIFY(!je::removeInstalledPlugin(plugins, "demo", &error));
        QVERIFY(QFile::exists(plugins + "/demo/project.txt"));
        writeFile(plugins + "/demo/plugin.json", R"({"id":"another"})");
        QVERIFY(!je::installPluginFolder(source, plugins, "demo", &error));
        QVERIFY(QFile::exists(plugins + "/demo/project.txt"));
        writeFile(plugins + "/demo/plugin.json", R"({"id":"demo"})");
        writeFile(dir.filePath("other.txt"), "outside");
        QVERIFY(QFile::link(dir.filePath("other.txt"), source + "/link.lnk"));
        QVERIFY(!je::installPluginFolder(source, plugins, "demo", &error));
        QVERIFY(QFile::exists(plugins + "/demo/project.txt"));
        QVERIFY(QFile::exists(dir.filePath("other.txt")));
    }

    void oversizedAndSelfContainingFoldersAreRejected() {
        QTemporaryDir dir;
        const auto source = dir.filePath("source");
        const auto plugins = dir.filePath("plugins");
        QString error;
        writeFile(source + "/plugin.json", QByteArray(1024 * 1024 + 1, ' ') + R"({"id":"demo"})");
        QVERIFY(!je::installPluginFolder(source, plugins, "demo", &error));
        writeFile(source + "/plugin.json", R"({"id":"demo"})");
        QVERIFY(!je::installPluginFolder(source, source + "/plugins", "demo", &error));
        QVERIFY(!QFile::exists(source + "/plugins/demo"));
    }

    void cancelledOrStalePlansAndFailedPublishKeepTheInstalledVersion() {
        QTemporaryDir dir;
        const auto source = dir.filePath("source");
        const auto plugins = dir.filePath("plugins");
        const auto target = dir.filePath("plugins/demo");
        writeFile(source + "/plugin.json", R"({"id":"demo","version":"2"})");
        writeFile(target + "/plugin.json", R"({"id":"demo","version":"1"})");
        writeFile(target + "/previous", "untouched");
        QString error;
        auto plan = je::planPluginInstall(source, plugins, "demo", &error);
        QVERIFY2(plan, qPrintable(error));
        QVERIFY(!je::installPlugin(*plan, true, &error));
        QVERIFY(!je::removePlugin(plugins, "demo", true, &error));
        QVERIFY(QFile::exists(target + "/previous"));
        writeFile(source + "/plugin.json", R"({"id":"demo","version":"3"})");
        QVERIFY(!je::installPlugin(*plan, false, &error));
        plan = je::planPluginInstall(source, plugins, "demo", &error);
        QVERIFY(plan);
        writeFile(target + "/plugin.json", R"({"id":"demo","version":"4"})");
        QVERIFY(!je::installPlugin(*plan, false, &error));
        QTemporaryDir broken(dir.filePath("stage-XXXXXX"));
        QVERIFY(broken.isValid());
        QVERIFY(!je::replacePluginTree(broken, target, &error));
        QVERIFY(QFile::exists(target + "/previous"));
        QVERIFY(!QFile::exists(broken.filePath("previous")));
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

    void aTranslationOnlyPluginAddsItsLanguage() {
        QTemporaryDir dir;
        const QString source = dir.filePath("repo/plugins/localization-ko");
        writeFile(source + "/plugin.json",
                  R"({"id": "localization-ko", "name": "Korean", "translations": [{"locale": "ko", "name": "한국어", "file": "ko.json"}]})");
        writeFile(source + "/ko.json", R"({"Save": "저장"})");
        const QString plugins = dir.filePath("config/plugins");
        QString error;
        QVERIFY2(je::installPluginFolder(source, plugins, "localization-ko", &error), qPrintable(error));
        je::PluginRegistry registry;
        registry.scan({}, {plugins}, {});
        const QList<je::PluginContribution> tables = registry.translations();
        QCOMPARE(tables.size(), 1);
        QCOMPARE(tables.first().locale, QString("ko"));
        QCOMPARE(tables.first().name, QString::fromUtf8("한국어"));
        QVERIFY(QFile::exists(tables.first().file));
    }

    void primaryServersPrecedeLanguageDefaultsOnlyWhenApplicable() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pluginDir = dir.filePath("plugins/tools");
        writeFile(pluginDir + "/plugin.json", R"j({
            "id": "tools", "formatVersion": 2,
            "primaryLanguageServers": [
                {"language": "python", "command": ["${pluginDir}/server", "${projectRoot}"],
                 "when": {"projectFiles": ["tools.toml"]}},
                {"language": "go", "command": ["other"]},
                {"command": ["invalid"]}
            ],
            "languageServers": [{"language": "python", "command": ["lint"]}]
        })j");
        auto& registry = je::PluginRegistry::instance();
        const auto reset = qScopeGuard([&registry] { registry.reload(); });
        const auto defaults = je::defaultServerCandidates("python");
        QVERIFY(!defaults.isEmpty());
        const QStringList plugins{dir.filePath("plugins")};
        registry.scan({}, plugins, {});
        QCOMPARE(registry.primaryLanguageServers().size(), 2);
        QCOMPARE(registry.languageServers().size(), 1);
        QCOMPARE(registry.errors().size(), 1);
        QCOMPARE(je::primaryServerCandidates("python", dir.path()), defaults);
        writeFile(dir.filePath("tools.toml"), {});
        auto expected = defaults;
        expected.prepend(QStringList{QDir::toNativeSeparators(pluginDir) + "/server", QDir::toNativeSeparators(dir.path())});
        QCOMPARE(je::primaryServerCandidates("python", dir.path()), expected);
        registry.scan({}, plugins, {"tools"});
        QVERIFY(registry.primaryLanguageServers().isEmpty());
        QCOMPARE(je::primaryServerCandidates("python", dir.path()), defaults);
    }

    void secondLanguageServersAreRead() {
        QString error;
        const auto info = je::parsePluginManifest(R"j({"id": "eslint", "languageServers": [
            {"language": "javascript", "command": ["vscode-eslint-language-server", "--stdio"], "when": {"projectFiles": ["eslint.config.js"]}},
            {"command": ["x"]}]})j", "C:/p/eslint", false, &error);
        QVERIFY(info.has_value());
        QCOMPARE(info->languageServers.size(), 1);
        QCOMPARE(info->languageServers.first().when.projectFiles, QStringList{"eslint.config.js"});
        QCOMPARE(info->warnings.size(), 1);
    }

    void repositoryJobsCanBeCancelledAndRejectCredentialUrls() {
        QVERIFY(je::validPluginRepository("https://example.invalid/plugins.git"));
        QVERIFY(je::validPluginRepository("git@example.invalid:plugins.git"));
        QVERIFY(!je::validPluginRepository("https://user:password@example.invalid/plugins.git"));
        QVERIFY(!je::validPluginRepository("-c"));
        QVERIFY(!je::validPluginRepository("https://example.invalid/plugins.git?token=private"));
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        writeFile(cache + "/index.json", "{}");
        auto blocker = std::make_shared<QSemaphore>();
        je::pluginFilePool()->start([blocker] { blocker->tryAcquire(1, 30000); });
        auto release = qScopeGuard([blocker] { blocker->release(); });
        je::PluginRepositorySync sync;
        QSignalSpy done(&sync, &je::PluginRepositorySync::finished);
        sync.sync("missing-git", dir.filePath("repo"), cache);
        QVERIFY(sync.isRunning());
        auto& tasks = je::BackgroundTasks::instance();
        QCOMPARE(tasks.active().size(), 1);
        tasks.cancel(tasks.active().first().id);
        blocker->release();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 5000);
        QVERIFY(!done.first().at(0).toBool());
        QVERIFY(!sync.isRunning());
        QVERIFY(tasks.active().isEmpty());
        QVERIFY(QFile::exists(cache + "/index.json"));
    }

    void theRealPluginRepositoryInstallsCleanly() {
        // 另一份倉庫（只讀）：複製到暫存資料夾，逐一照 index.json 安裝並驗證
        // The plugin repository (read-only): clone it to a temporary folder, then install and validate
        // every entry of index.json.
        const QString program = QStandardPaths::findExecutable("git");
        const QString repository = "D:/Codes/JEditorNative_Plugins";
        if (program.isEmpty() || !QDir(repository + "/.git").exists()) {
            QSKIP("the plugin repository is not on this machine");
        }
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        je::PluginRepositorySync sync;
        QSignalSpy done(&sync, &je::PluginRepositorySync::finished);
        sync.sync(program, QUrl::fromLocalFile(repository).toString(), cache);
        QVERIFY(done.wait(120000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(!sync.entries().isEmpty());
        QFile index(cache + "/index.json");
        QVERIFY(index.open(QIODevice::ReadOnly));
        QString error;
        const auto entries = je::parseMarketplaceIndex(index.readAll(), &error);
        QVERIFY2(entries.has_value() && !entries->isEmpty(), qPrintable(error));
        const QString plugins = dir.filePath("plugins");
        for (const je::MarketplaceEntry& entry : *entries) {
            QVERIFY2(je::installPluginFolder(cache + u'/' + entry.path, plugins, entry.id, &error),
                     qPrintable(entry.id + ": " + error));
        }
        je::PluginRegistry registry;
        registry.scan({}, {plugins}, {});
        QCOMPARE(registry.plugins().size(), entries->size());
        QCOMPARE(sync.entries().size(), entries->size());
        QVERIFY2(registry.errors().isEmpty(), qPrintable(registry.errors().join('\n')));
        qInfo("%d plugins, %d commands, %d formatters, %d templates, %d second servers, %d translation tables",
              static_cast<int>(registry.plugins().size()), static_cast<int>(registry.commands().size()),
              static_cast<int>(registry.formatters().size()), static_cast<int>(registry.fileTemplates().size()),
              static_cast<int>(registry.languageServers().size()), static_cast<int>(registry.translations().size()));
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
        QVERIFY2(QFile::exists(cache + "/plugins/b/plugin.json"), "A failed refresh removed the usable cache");
    }
};

QTEST_GUILESS_MAIN(TestPluginMarketplace)
#include "test_plugin_marketplace.moc"
