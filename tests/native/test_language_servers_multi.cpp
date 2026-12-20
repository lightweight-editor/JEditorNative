#include "core/ExtraLanguageServers.h"
#include "core/LspFeatures.h"
#include "core/LspTypes.h"
#include "core/PluginCommands.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QtTest>

namespace {

const QString kRoot = QStringLiteral("C:/work/site");

// 一個專案裡同時有 ESLint 與 Tailwind 的設定檔 / A project with both an ESLint and a Tailwind config.
je::PathExists projectWith(const QStringList& files) {
    QSet<QString> present;
    for (const QString& file : files) {
        present.insert(QDir(kRoot).filePath(file));
    }
    return [present](const QString& path) { return present.contains(path); };
}

je::PluginLanguageServer server(const QString& plugin, const QString& language, const QStringList& command,
                                const QStringList& projectFiles, bool formatting = false) {
    je::PluginLanguageServer entry;
    entry.pluginId = plugin;
    entry.language = language;
    entry.command = command;
    entry.when.projectFiles = projectFiles;
    entry.formatting = formatting;
    return entry;
}

je::ExtraServerSources webSources() {
    je::ExtraServerSources sources;
    sources.plugins = {
        server("eslint", "javascript", {"vscode-eslint-language-server", "--stdio"}, {"eslint.config.js", ".eslintrc.json"}, true),
        server("tailwind", "javascript", {"tailwindcss-language-server", "--stdio"}, {"tailwind.config.js"}),
        server("tailwind", "html", {"tailwindcss-language-server", "--stdio"}, {"tailwind.config.js"}),
        server("eslint", "html", {"vscode-eslint-language-server", "--stdio"}, {"eslint.config.js"}),
    };
    return sources;
}

je::Diagnostic diagnostic(const QString& message, const QString& source) {
    je::Diagnostic entry;
    entry.message = message;
    entry.source = source;
    return entry;
}

je::CompletionEntry completion(const QString& label, int kind, const QString& detail = {}) {
    je::CompletionEntry entry;
    entry.label = label;
    entry.kind = kind;
    entry.detail = detail;
    return entry;
}

je::CodeActionEntry action(const QString& title) {
    je::CodeActionEntry entry;
    entry.title = title;
    return entry;
}

constexpr int kKindClass = 7;
constexpr int kKindConstant = 21;

}  // namespace

class TestLanguageServersMulti : public QObject {
    Q_OBJECT

private slots:
    // ESLint 與 Tailwind 同時成立時兩個都要啟動（以前每種語言只用第一個）
    // With both ESLint and Tailwind configured, both start (each language used to take only the first).
    void resolvesEveryExtraServerWhoseConditionHolds() {
        const auto exists = projectWith({"eslint.config.js", "tailwind.config.js"});
        const QList<je::ExtraServerSpec> html = je::resolveExtraServers("html", kRoot, webSources(), exists);
        QCOMPARE(html.size(), 2);
        QCOMPARE(html.at(0).id, QString("plugin:tailwind:0"));
        QCOMPARE(html.at(0).command, QStringList({"tailwindcss-language-server", "--stdio"}));
        QCOMPARE(html.at(1).id, QString("plugin:eslint:0"));
        const QList<je::ExtraServerSpec> script = je::resolveExtraServers("javascript", kRoot, webSources(), exists);
        QCOMPARE(script.size(), 2);
        QCOMPARE(script.at(0).id, QString("plugin:eslint:0"));
        QCOMPARE(je::formattingServerIndex(script), 0);
        QCOMPARE(je::formattingServerIndex(html), -1);
    }

    void startsOnlyServersWhoseConditionHolds() {
        const auto exists = projectWith({"tailwind.config.js"});
        const QList<je::ExtraServerSpec> html = je::resolveExtraServers("html", kRoot, webSources(), exists);
        QCOMPARE(html.size(), 1);
        QCOMPARE(html.first().id, QString("plugin:tailwind:0"));
        QVERIFY(je::resolveExtraServers("css", kRoot, webSources(), exists).isEmpty());
        QVERIFY(je::resolveExtraServers("html", QString(), webSources(), exists).isEmpty());
    }

    void pythonKeepsRuffAndAddsPluginServers() {
        je::ExtraServerSources sources;
        sources.plugins = {server("mypy", "python", {"dmypy-ls"}, {})};
        const auto none = projectWith({});
        const QList<je::ExtraServerSpec> specs = je::resolveExtraServers("python", kRoot, sources, none);
        QCOMPARE(specs.size(), 2);
        QCOMPARE(specs.at(0).id, QString("builtin:ruff"));
        QCOMPARE(specs.at(0).command, QStringList({"ruff", "server"}));
        QCOMPARE(specs.at(1).id, QString("plugin:mypy:0"));
        sources.skipBuiltIn = true;
        QCOMPARE(je::resolveExtraServers("python", kRoot, sources, none).size(), 1);
    }

    // 舊的 linter/<語言> 單一指令照樣可讀；none 關掉全部；多行是多個伺服器
    // The old single-command linter/<language> value still reads the same; none turns all off; lines are several servers.
    void settingStaysBackwardCompatible() {
        je::ExtraServerSources sources;
        sources.plugins = {server("mypy", "python", {"dmypy-ls"}, {})};
        const auto none = projectWith({});
        sources.setting = QStringLiteral("  \"C:/Tools/ruff.exe\" server --preview  ");
        QList<je::ExtraServerSpec> specs = je::resolveExtraServers("python", kRoot, sources, none);
        QCOMPARE(specs.size(), 2);
        QCOMPARE(specs.at(0).id, QString("setting:0"));
        QCOMPARE(specs.at(0).command, QStringList({"C:/Tools/ruff.exe", "server", "--preview"}));
        sources.setting = QStringLiteral("none");
        QVERIFY(je::resolveExtraServers("python", kRoot, sources, none).isEmpty());
        sources.setting = QStringLiteral("ruff server\n\npylsp\nruff server");
        specs = je::resolveExtraServers("python", kRoot, sources, none);
        QCOMPARE(specs.size(), 3);
        QCOMPARE(specs.at(1).command, QStringList({"pylsp"}));
        QCOMPARE(specs.at(2).id, QString("plugin:mypy:0"));
    }

    void pluginDirectoryIsSubstituted() {
        je::ExtraServerSources sources;
        sources.plugins = {server("tw", "css", {"node", "${pluginDir}"}, {})};
        sources.pluginDirectory = [](const QString& id) { return id == "tw" ? QStringLiteral("C:/plugins/tw") : QString(); };
        const QList<je::ExtraServerSpec> specs = je::resolveExtraServers("css", kRoot, sources, projectWith({}));
        QCOMPARE(specs.size(), 1);
        QCOMPARE(specs.first().command, QStringList({"node", QDir::toNativeSeparators("C:/plugins/tw")}));
    }

    void formattingFlagIsReadFromTheManifest() {
        QStringList warnings;
        const auto parsed = je::parsePluginLanguageServers(
            QJsonDocument::fromJson(R"j([{"language": "javascript", "command": ["eslint-ls"], "formatting": true},
                                         {"language": "javascript", "command": ["tailwind-ls"]}])j")
                .array(),
            "web", &warnings);
        QVERIFY(warnings.isEmpty());
        QCOMPARE(parsed.size(), 2);
        QVERIFY(parsed.at(0).formatting);
        QVERIFY(!parsed.at(1).formatting);
    }

    // 每個伺服器的診斷只被自己的 publishDiagnostics 換掉 / Each server's set is replaced only by its own publish.
    void diagnosticsAreReplacedPerServer() {
        QHash<QString, QList<je::Diagnostic>> byServer;
        je::replaceServerDiagnostics(byServer, "js\nplugin:tailwind:0", {diagnostic("conflicting classes", "tailwind")});
        je::replaceServerDiagnostics(byServer, QString(), {diagnostic("type error", "ts")});
        je::replaceServerDiagnostics(byServer, "js\nplugin:eslint:0", {diagnostic("no-unused-vars", "eslint")});
        QList<je::Diagnostic> merged = je::mergeServerDiagnostics(byServer);
        QCOMPARE(merged.size(), 3);
        QCOMPARE(merged.at(0).source, QString("ts"));
        QCOMPARE(merged.at(1).source, QString("eslint"));
        QCOMPARE(merged.at(2).source, QString("tailwind"));
        je::replaceServerDiagnostics(byServer, "js\nplugin:eslint:0", {});
        merged = je::mergeServerDiagnostics(byServer);
        QCOMPARE(merged.size(), 2);
        QCOMPARE(merged.at(1).source, QString("tailwind"));
        je::replaceServerDiagnostics(byServer, QString(), {diagnostic("other", "ts"), diagnostic("more", "ts")});
        QCOMPARE(je::mergeServerDiagnostics(byServer).size(), 3);
        QVERIFY(byServer.contains("js\nplugin:tailwind:0"));
    }

    void completionsAreDeduplicatedPrimaryFirst() {
        const QList<je::CompletionEntry> merged = je::mergeCompletions({
            {completion("flex", kKindConstant, "primary"), completion("Flex", kKindClass)},
            {completion("flex", kKindConstant, "tailwind"), completion("flex", kKindClass), completion("grid", kKindConstant)},
            {},
        });
        QCOMPARE(merged.size(), 4);
        QCOMPARE(merged.at(0).detail, QString("primary"));
        QCOMPARE(merged.at(2).label, QString("flex"));
        QCOMPARE(merged.at(2).kind, kKindClass);
        QCOMPARE(merged.at(3).label, QString("grid"));
        QVERIFY(je::mergeCompletions({}).isEmpty());
    }

    void codeActionsAreConcatenatedWithTheirServer() {
        const QList<je::CodeActionEntry> merged =
            je::concatCodeActions({action("Add import")}, {{"plugin:eslint:0", {action("Fix all"), action("Disable rule")}},
                                                           {"plugin:tailwind:0", {action("Sort classes")}}});
        QCOMPARE(merged.size(), 4);
        QVERIFY(!merged.at(0).fromLinter);
        QVERIFY(merged.at(0).serverId.isEmpty());
        QVERIFY(merged.at(1).fromLinter);
        QCOMPARE(merged.at(2).serverId, QString("plugin:eslint:0"));
        QCOMPARE(merged.at(3).serverId, QString("plugin:tailwind:0"));
    }

    void hoverUsesExtrasOnlyWhenThePrimaryHasNone() {
        QCOMPARE(je::mergeHoverText("def f()", {"tailwind"}), QString("def f()"));
        QCOMPARE(je::mergeHoverText("  ", {"", ".flex { display: flex }", "eslint rule"}),
                 QString(".flex { display: flex }\n\neslint rule"));
        QVERIFY(je::mergeHoverText(QString(), {}).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestLanguageServersMulti)
#include "test_language_servers_multi.moc"
