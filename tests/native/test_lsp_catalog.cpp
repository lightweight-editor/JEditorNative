#include "core/LspProviders.h"
#include "core/Interpreter.h"
#include "core/Settings.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

je::PluginInfo contribution(const QString& id, const QString& language, const QStringList& command) {
    je::PluginInfo result;
    result.id = id;
    result.languageServers.append({id, language, command, {}});
    return result;
}

}  // namespace

class TestLspCatalog : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void init() {
        je::openSettings()->clear();
        cancelled_ = false;
    }

    void enabledMatchesKeepRegistryOrderAndOnlyDistinctResolvedCommands() {
        QTemporaryDir project;
        QVERIFY(project.isValid());
        const auto program = QCoreApplication::applicationFilePath();
        auto disabled = contribution("disabled", "html", {program, "disabled"});
        disabled.enabled = false;
        auto missing = contribution("missing", "html", {project.filePath("missing.exe")});
        auto wrongLanguage = contribution("other", "css", {program, "other"});
        auto eslint = contribution("eslint", "html", {program, "eslint", "${projectRoot}"});
        eslint.languageServers[0].when.projectFiles = {"eslint.config.js"};
        auto tailwind = contribution("tailwind", "html", {"${pluginDir}/" + QFileInfo(program).fileName(), "tailwind"});
        tailwind.directory = QFileInfo(program).absolutePath();
        auto duplicate = contribution("duplicate", "html", {program, "tailwind"});
        auto primaryAgain = contribution("primaryAgain", "html", {program, "primary"});
        je::LspCatalog catalog{"html", project.path(), project.path(), {{program, "primary"}},
                               {disabled, missing, wrongLanguage, eslint, tailwind, duplicate, primaryAgain}};
        auto plan = je::resolveProviders(catalog, cancelled_);
        QCOMPARE(plan.providers.size(), 2);
        QCOMPARE(plan.providers[0].role, je::ProviderRole::Primary);
        QCOMPARE(plan.providers[1].role, je::ProviderRole::Additional);
        QCOMPARE(plan.providers[1].id, "plugin:tailwind:0");
        QFile marker(project.filePath("eslint.config.js"));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.close();
        plan = je::resolveProviders(catalog, cancelled_);
        QCOMPARE(plan.providers.size(), 3);
        QCOMPARE(plan.providers[1].id, "plugin:eslint:0");
        QCOMPARE(plan.providers[1].command, (QStringList{program, "eslint", QDir::toNativeSeparators(project.path())}));
        QCOMPARE(plan.providers[2].id, "plugin:tailwind:0");
        QCOMPARE(plan.providers[2].command, (QStringList{program, "tailwind"}));
    }

    void explicitOverridesReplaceDefaultsAndNoneDisablesAdditionalServers() {
        QTemporaryDir project;
        const auto program = QCoreApplication::applicationFilePath();
        const auto plugin = contribution("plugin", "html", {program, "default"});
        je::LspCatalog catalog{"html", project.path(), project.path(), {{program}}, {plugin}};
        auto settings = je::openSettings();
        settings->setValue("lsp/html", QStringLiteral("\"%1\" custom").arg(program));
        settings->setValue("linter/html", QStringLiteral("\"%1\" \"argument with spaces\"").arg(program));
        settings->sync();
        auto plan = je::resolveProviders(catalog, cancelled_);
        QCOMPARE(plan.providers.size(), 3);
        QCOMPARE(plan.providers[2].id, "plugin:plugin:0");
        QCOMPARE(plan.providers[0].command, (QStringList{program, "custom"}));
        QCOMPARE(plan.providers[1].command, (QStringList{program, "argument with spaces"}));
        settings->setValue("linter/html", " none ");
        settings->sync();
        plan = je::resolveProviders(catalog, cancelled_);
        QCOMPARE(plan.providers.size(), 1);
        QCOMPARE(plan.providers.first().role, je::ProviderRole::Primary);
        settings->setValue("linter/html", QStringLiteral("\"%1\" custom").arg(program));
        settings->sync();
        QCOMPARE(je::resolveProviders(catalog, cancelled_).providers.size(), 2);
        settings->setValue("lsp/html", project.filePath("missing.exe"));
        settings->sync();
        plan = je::resolveProviders(catalog, cancelled_);
        QVERIFY(plan.primaryConfigured);
        QCOMPARE(plan.providers.size(), 2);
        QCOMPARE(plan.providers.first().role, je::ProviderRole::Additional);
        cancelled_ = true;
        QVERIFY(je::resolveProviders(catalog, cancelled_).providers.isEmpty());
    }

    void oneManifestCannotLaunchUnboundedCommands() {
        QTemporaryDir project;
        je::LspCatalog catalog{"html", project.path(), project.path(), {}, {}};
        const auto program = QCoreApplication::applicationFilePath();
        auto plugin = contribution("many", "html", {program, "0"});
        for (int i = 1; i < 100; ++i) {
            plugin.languageServers.append({plugin.id, "html", {program, QString::number(i)}, {}});
        }
        catalog.plugins.append(plugin);
        const auto plan = je::resolveProviders(catalog, cancelled_);
        QVERIFY(plan.truncated);
        QCOMPARE(plan.providers.size(), 16);
        for (qsizetype i = 0; i < plan.providers.size(); ++i) {
            QCOMPARE(plan.providers[i].command.last(), QString::number(i));
        }
    }

    void bundledServersStayLightUnlessAnEnabledPluginContributes() {
        QTemporaryDir package;
        QVERIFY(QDir(package.path()).mkpath("servers"));
        const auto program = QCoreApplication::applicationFilePath();
        const auto ty = package.filePath("servers/" + je::executableName("ty"));
        const auto docs = package.filePath(je::executableName("JEditorDocs"));
        QVERIFY(QFile::copy(program, ty));
        QVERIFY(QFile::copy(program, docs));
        je::LspCatalog python{"python", package.path(), package.path(), {{program}}, {}};
        auto plan = je::resolveProviders(python, cancelled_);
        QCOMPARE(plan.providers.size(), 1);
        QCOMPARE(plan.providers.first().command, (QStringList{ty, "server"}));
        python.plugins.append(contribution("lint", "python", {program, "lint"}));
        plan = je::resolveProviders(python, cancelled_);
        QCOMPARE(plan.providers.size(), 2);
        QCOMPARE(plan.providers.last().id, "plugin:lint:0");
        for (const auto& id : {QString("json"), QString("jsonc"), QString("markdown")}) {
            je::LspCatalog catalog{id, package.path(), package.path(), {{program}}, {}};
            plan = je::resolveProviders(catalog, cancelled_);
            QCOMPARE(plan.providers.size(), 1);
            QCOMPARE(plan.providers.first().command, (QStringList{docs, id}));
        }
    }

private:
    QTemporaryDir config_;
    std::atomic_bool cancelled_{false};
};

QTEST_GUILESS_MAIN(TestLspCatalog)
#include "test_lsp_catalog.moc"
