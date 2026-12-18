#include "core/Settings.h"
#include "core/SettingsRepository.h"
#include "core/SettingsTransfer.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

namespace {

using je::SettingsCategory;

void write(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

bool git(const QString& folder, const QStringList& arguments) {
    QProcess process;
    process.setWorkingDirectory(folder);
    process.start(je::gitExecutable(), arguments);
    return process.waitForFinished(30000) && process.exitCode() == 0;
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// 把合法匯出檔改掉一處，看是否整份被拒 / Alter one field of a valid export and expect the whole file to be refused.
QByteArray tampered(const QByteArray& valid, const QString& section, const QString& key, const QJsonValue& value) {
    auto object = QJsonDocument::fromJson(valid).object();
    if (section.isEmpty()) {
        object.insert(key, value);
    } else {
        auto inner = object.value(section).toObject();
        inner.insert(key, value);
        object.insert(section, inner);
    }
    return QJsonDocument(object).toJson();
}

}  // namespace

class TestSettingsTransfer : public QObject {
    Q_OBJECT

private slots:
    void onlyAllowlistedKeysAndFilesHaveACategory() {
        QVERIFY(je::settingsCategoryOf("keymap/GoToFile") == SettingsCategory::Keymap);
        QVERIFY(je::settingsCategoryOf("appearance/theme") == SettingsCategory::Appearance);
        QVERIFY(je::settingsCategoryOf("plugins/disabled") == SettingsCategory::Plugins);
        QVERIFY(je::settingsCategoryOf("vcs/gitExecutable") == SettingsCategory::Tools);
        for (const QString key : {"window/geometry", "project/last", "database/sources", "run/interpreter",
                                  "git/commitMessages", "project-1234/root", "editor/", "plugins/other", "keymap"}) {
            QVERIFY2(!je::settingsCategoryOf(key), qPrintable(key));
        }
        QVERIFY(je::settingsFileCategory("snippets.json") == SettingsCategory::LiveTemplates);
        QVERIFY(je::settingsFileCategory("colors/My Scheme (2).icls") == SettingsCategory::ColorSchemes);
        for (const QString path : {"colors/../snippets.json", "colors/sub/a.json", "colors/.hidden.json", "colors/a.txt",
                                   "other.json", "../snippets.json", "colors/a..json/../../x.json"}) {
            QVERIFY2(!je::settingsFileCategory(path), qPrintable(path));
        }
    }

    void exportRoundTripsSettingsAndUserFilesButNeverMachineState() {
        QTemporaryDir source;
        QSettings settings(source.filePath("source.ini"), QSettings::IniFormat);
        settings.setValue("appearance/theme", "light");
        settings.setValue("keymap/GoToFile", QStringList{"Ctrl+Shift+N", "Ctrl+Alt+N"});
        settings.setValue("editor/rightMargin", "100");
        settings.setValue("window/geometry", QByteArray("\x01\x02", 2));
        settings.setValue("database/sources", "secret");
        settings.setValue("project/last", "C:/work");
        write(source.filePath("snippets.json"), R"j([{"trigger":"mn","body":"main()"}])j");
        write(source.filePath("colors/Night.json"), "{\"name\":\"夜\"}");
        write(source.filePath("colors/readme.txt"), "ignored");
        auto bundle = je::collectSettings(settings, je::allSettingsCategories());
        QVERIFY(je::collectSettingsFiles(bundle, source.path()));
        const QByteArray exported = je::encodeSettings(bundle);
        QVERIFY(!exported.contains("secret") && !exported.contains("C:/work"));
        const auto decoded = je::decodeSettings(exported);
        QVERIFY(decoded);
        QCOMPARE(decoded->categories, je::allSettingsCategories());
        QCOMPARE(decoded->values.keys(), QStringList({"appearance/theme", "editor/rightMargin", "keymap/GoToFile"}));
        QCOMPARE(decoded->values.value("keymap/GoToFile").toStringList(), QStringList({"Ctrl+Shift+N", "Ctrl+Alt+N"}));
        QCOMPARE(decoded->files.keys(), QStringList({"colors/Night.json", "snippets.json"}));
        QCOMPARE(decoded->files.value("colors/Night.json"), QByteArray("{\"name\":\"夜\"}"));
    }

    void importReplacesOnlyTheChosenCategories() {
        QTemporaryDir dir;
        QSettings source(dir.filePath("source.ini"), QSettings::IniFormat);
        source.setValue("keymap/GoToFile", "Ctrl+Shift+N");
        source.setValue("editor/rightMargin", "80");
        write(dir.filePath("source/snippets.json"), "[]");
        write(dir.filePath("source/colors/Day.icls"), "<scheme/>");
        auto bundle = je::collectSettings(source, je::allSettingsCategories());
        QVERIFY(je::collectSettingsFiles(bundle, dir.filePath("source")));
        const auto decoded = je::decodeSettings(je::encodeSettings(bundle));
        QVERIFY(decoded);
        QSettings target(dir.filePath("target.ini"), QSettings::IniFormat);
        target.setValue("keymap/Obsolete", "F9");
        target.setValue("editor/rightMargin", "120");
        target.setValue("window/state", "kept");
        const QList<SettingsCategory> chosen{SettingsCategory::Keymap, SettingsCategory::ColorSchemes};
        QVERIFY(je::writeSettingsFiles(*decoded, chosen, dir.filePath("target")));
        je::applySettingsValues(*decoded, chosen, target);
        QCOMPARE(target.value("keymap/GoToFile").toString(), QString("Ctrl+Shift+N"));
        QVERIFY(!target.contains("keymap/Obsolete"));
        QCOMPARE(target.value("editor/rightMargin").toString(), QString("120"));
        QCOMPARE(target.value("window/state").toString(), QString("kept"));
        QCOMPARE(read(dir.filePath("target/colors/Day.icls")), QByteArray("<scheme/>"));
        QVERIFY(!QFile::exists(dir.filePath("target/snippets.json")));
    }

    void repositoryPushesAndPullsTheExport() {
        QTemporaryDir dir;
        const QString remote = dir.filePath("remote.git");
        QVERIFY(git(dir.path(), {"init", "--bare", "-b", "main", remote}));
        for (const QString clone : {"a", "b"}) {
            QVERIFY(git(dir.path(), {"clone", remote, clone}));
            QVERIFY(git(dir.filePath(clone), {"config", "user.name", "Settings Test"}));
            QVERIFY(git(dir.filePath(clone), {"config", "user.email", "settings@example.invalid"}));
        }
        QSettings source(dir.filePath("source.ini"), QSettings::IniFormat);
        source.setValue("keymap/GoToFile", "Ctrl+Alt+G");
        const QByteArray encoded = je::encodeSettings(je::collectSettings(source, {SettingsCategory::Keymap}));
        const auto cancelled = std::make_shared<std::atomic_bool>(false);
        const auto pushed = je::pushSettingsRepository(je::gitExecutable(), dir.filePath("a"), encoded, cancelled);
        QVERIFY2(pushed.problem == je::SettingsRepositoryResult::Problem::None, qPrintable(pushed.detail));
        QVERIFY(pushed.committed);
        QVERIFY(!je::pushSettingsRepository(je::gitExecutable(), dir.filePath("a"), encoded, cancelled).committed);
        const auto pulled = je::pullSettingsRepository(je::gitExecutable(), dir.filePath("b"), cancelled);
        QVERIFY2(pulled.bundle, qPrintable(pulled.detail));
        QCOMPARE(pulled.bundle->values.value("keymap/GoToFile").toString(), QString("Ctrl+Alt+G"));
        QDir().mkpath(dir.filePath("a/sub"));
        QVERIFY(je::pushSettingsRepository(je::gitExecutable(), dir.filePath("a/sub"), encoded, cancelled).problem
                == je::SettingsRepositoryResult::Problem::NotRepository);
    }

    void tamperedOrForeignFilesAreRefusedWhole() {
        QTemporaryDir dir;
        QSettings source(dir.filePath("source.ini"), QSettings::IniFormat);
        source.setValue("keymap/GoToFile", "Ctrl+Shift+N");
        const QByteArray valid = je::encodeSettings(je::collectSettings(source, {SettingsCategory::Keymap}));
        QVERIFY(je::decodeSettings(valid));
        const QList<QByteArray> refused{
            QByteArray("not json"),
            QByteArray("[]"),
            tampered(valid, {}, "format", "other-editor"),
            tampered(valid, {}, "version", 2),
            tampered(valid, {}, "categories", QJsonArray{"keymap", "keymap"}),
            tampered(valid, {}, "categories", QJsonArray{"keymap", "everything"}),
            tampered(valid, "settings", "window/geometry", "x"),
            tampered(valid, "settings", "editor/rightMargin", "80"),
            tampered(valid, "settings", "keymap/Bad", 5),
            tampered(valid, "settings", "keymap/Bad", QJsonArray{1}),
            tampered(valid, "files", "colors/a.json", "AAAA"),
            tampered(tampered(valid, {}, "categories", QJsonArray{"keymap", "colorSchemes"}), "files",
                     "colors/../../evil.json", "AAAA"),
            tampered(tampered(valid, {}, "categories", QJsonArray{"keymap", "colorSchemes"}), "files", "colors/a.json",
                     "not base64!"),
            QByteArray(je::kMaxSettingsExport + 1, ' '),
        };
        for (const auto& data : refused) {
            QVERIFY2(!je::decodeSettings(data), data.left(120).constData());
        }
    }
};

QTEST_GUILESS_MAIN(TestSettingsTransfer)
#include "test_settings_transfer.moc"
