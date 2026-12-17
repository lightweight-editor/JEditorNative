#include "TextMateFixtures.h"
#include "core/BackgroundTasks.h"
#include "core/LanguageRegistry.h"
#include "syntax/TextMateImport.h"
#include "ui/CodeEditor.h"
#include "ui/PluginCommands.h"
#include "ui/PluginJobs.h"
#include "ui/PluginSettingsPages.h"
#include "ui/Theme.h"

#include <QDir>
#include <QFile>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextLayout>
#include <QTreeWidget>
#include <QtTest>

namespace {

void put(const QString& path, const QByteArray& bytes) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

class TestTextMateImport : public QObject {
    Q_OBJECT

private slots:
    void bundleContainsOnlyValidatedGrammarsAndPreservesPreviousInstallOnFailure() {
        QTemporaryDir source;
        QTemporaryDir target;
        const auto bundle = source.filePath("Samples.tmBundle");
        const auto first = bundle + "/Syntaxes/Notes.tmLanguage.json";
        put(first, kJson);
        put(bundle + "/Syntaxes/Program.tmLanguage", kXml);
        put(bundle + "/Commands/View.tmCommand", "not executable");
        put(bundle + "/Support/plugin.json", "{\"id\":\"bad\"}");
        const std::atomic_bool token = false;
        QString error;
        auto plan = je::planTextMateInstall(bundle, target.path(), token, &error);
        QVERIFY2(plan, qPrintable(error));
        const auto id = plan->id;
        QVERIFY(je::validPluginId(id));
        QVERIFY2(je::installPlugin(*plan, token, &error), qPrintable(error));
        const auto folder = target.filePath(id);
        const auto manifest = read(folder + "/plugin.json");
        const auto plugin = je::parsePluginManifest(manifest, folder, false, &error);
        QVERIFY(plugin);
        QCOMPARE(plugin->languages.size(), 2);
        QVERIFY(plugin->commands.isEmpty());
        QVERIFY(!QFileInfo::exists(folder + "/Commands"));
        QVERIFY(!QFileInfo::exists(folder + "/Support"));
        je::LanguageRegistry registry;
        registry.rebuild({*plugin});
        QVERIFY(!registry.idForPath("page.jn").isEmpty());
        QVERIFY(!registry.idForPath("source.je").isEmpty());
        QVERIFY(registry.idForPath("page.jn") != registry.idForPath("source.je"));
        put(first, "broken");
        QVERIFY(!je::planTextMateInstall(bundle, target.path(), token, &error));
        QCOMPARE(read(folder + "/plugin.json"), manifest);
        put(first, kJson);
        const auto update = je::planTextMateInstall(bundle, target.path(), token, &error);
        QVERIFY(update);
        QCOMPARE(update->id, id);
        QVERIFY(!update->installedDigest.isEmpty());
        const std::atomic_bool stop = true;
        QVERIFY(!je::planTextMateInstall(bundle, target.path(), stop, &error));
        QVERIFY(!je::installPlugin(*update, stop, &error));
        QCOMPARE(read(folder + "/plugin.json"), manifest);
    }

    void grammarExtensionsKeepExistingLanguageServersAndMatchCompoundSuffixes() {
        QTemporaryDir source;
        QTemporaryDir target;
        const auto path = source.filePath("notes.tmLanguage.json");
        const auto data = QByteArray(kJson).replace("\"jn\",\"JNotes\"", "\"jn\",\"py\",\"notes.txt\",\"JNotes\"");
        put(path, data);
        const std::atomic_bool token = false;
        QString error;
        const auto plan = je::planTextMateInstall(path, target.path(), token, &error);
        QVERIFY2(plan, qPrintable(error));
        QVERIFY2(je::installPlugin(*plan, token, &error), qPrintable(error));
        je::PluginRegistry plugins;
        plugins.scan({je::PluginRegistry::builtInPluginRoot()}, {target.path()}, {});
        je::LanguageRegistry languages;
        languages.rebuild(plugins.plugins());
        QCOMPARE(languages.idForPath("hello.py"), QString("python"));
        const auto mode = languages.idForPath("a.jn");
        QVERIFY(!mode.isEmpty());
        QCOMPARE(languages.idForPath("JNotes"), mode);
        QCOMPARE(languages.idForPath("summary.notes.txt"), mode);
    }

    void dropsUnsafeOversizedAndUnrelatedInputs() {
        QTemporaryDir source;
        QTemporaryDir target;
        const std::atomic_bool token = false;
        const auto check = [&](const QString& filename, const QByteArray& bytes) {
            const auto path = source.filePath(filename);
            put(path, bytes);
            QString error;
            QVERIFY(!je::planTextMateInstall(path, target.path(), token, &error));
            QVERIFY(!error.isEmpty());
        };
        check("tool.cmd", kJson);
        check("bad.tmLanguage", "<plist><dict></dict></plist>");
        check("large.tmLanguage.json", QByteArray(je::kMaxTextMateBytes + 1, '#'));
        QString error;
        QVERIFY(!je::planTextMateInstall(source.path(), target.path(), token, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(QDir(target.path()).isEmpty());
    }

    void singleGrammarInstallsAfterSettingsCloseAndAppliesToANewTab() {
        QTemporaryDir profile;
        const auto old = qgetenv("JEDITOR_CONFIG_DIR");
        qputenv("JEDITOR_CONFIG_DIR", profile.path().toUtf8());
        const auto reset = qScopeGuard([old] { qputenv("JEDITOR_CONFIG_DIR", old); });
        je::PluginRegistry::instance().reload();
        je::LanguageRegistry::instance().rebuild(je::PluginRegistry::instance().plugins());
        const auto grammar = profile.filePath("note.tmLanguage.json");
        put(grammar, kJson);
        QSignalSpy events(&je::PluginEvents::instance(), &je::PluginEvents::pluginsChanged);
        QString id;
        {
            je::PluginsSettingsPage page;
            const auto* menu = page.findChild<QMenu*>("textMateMenu");
            QVERIFY(menu);
            QCOMPARE(menu->actions().size(), 2);
            std::optional<je::PluginInstallPlan> plan;
            QString message;
            je::inspectTextMate(&page, grammar, [&](const auto& result, const QString& error) {
                plan = result;
                message = error;
            });
            QVERIFY(!plan);
            QVERIFY(!je::BackgroundTasks::instance().active().isEmpty());
            QTRY_VERIFY(plan.has_value() || !message.isEmpty());
            QVERIFY2(plan, qPrintable(message));
            id = plan->id;
            je::runPluginChange(&page, *plan);
        }
        QTRY_COMPARE(events.size(), 1);
        QVERIFY(!events.first().first().toBool());
        QVERIFY(je::PluginRegistry::instance().plugin(id));
        const auto file = profile.filePath("main.jn");
        put(file, "let a = 32\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(file, nullptr));
        QCOMPARE(editor.languageId(), je::LanguageRegistry::instance().idForPath(file));
        QTRY_VERIFY(!editor.document()->firstBlock().layout()->formats().isEmpty());
        const auto expected = je::currentTheme().tokens.at(static_cast<std::size_t>(je::TokenStyle::Keyword));
        QCOMPARE(editor.document()->firstBlock().layout()->formats().first().format.foreground(), expected.foreground());
        je::PluginsSettingsPage installed;
        auto* listing = installed.findChild<QTreeWidget*>();
        auto* remove = installed.findChild<QPushButton*>("removeInstalledPlugin");
        QVERIFY(listing && remove);
        const auto entries = listing->findItems("JNotes", Qt::MatchExactly);
        QCOMPARE(entries.size(), 1);
        listing->setCurrentItem(entries.first());
        QVERIFY(remove->isEnabled());
        const je::MarketplaceEntry entry{id, "JNotes", {}, {}, {}, {}};
        je::runPluginChange(&installed, je::MarketplaceChange{je::MarketplaceChange::Action::Remove, {}, {entry}});
        QTRY_COMPARE(events.size(), 2);
        QVERIFY(!je::PluginRegistry::instance().plugin(id));
        QVERIFY(je::LanguageRegistry::instance().idForPath(file).isEmpty());
        QVERIFY(!remove->isEnabled());
    }
};

QTEST_MAIN(TestTextMateImport)
#include "test_textmate_import.moc"
