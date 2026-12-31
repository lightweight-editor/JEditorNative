#include "core/LanguageRegistry.h"
#include "core/LanguageServers.h"
#include "core/PluginRegistry.h"
#include "syntax/RuleHighlighter.h"
#include "syntax/SyntaxTree.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

namespace {

void writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

// 一行上色的結果：每個字元的樣式 / The result of colouring one line: each character's style.
struct Line {
    QList<je::TokenStyle> styles;
    int state = -1;
};

Line colour(const je::HighlightRules& rules, const QString& text, int previous = -1) {
    Line line;
    line.styles = QList<je::TokenStyle>(text.size(), je::TokenStyle::None);
    line.state = rules.highlightLine(text, previous, [&line](int start, int length, je::TokenStyle style) {
        for (int i = start; i < start + length; ++i) {
            line.styles[i] = style;
        }
    });
    return line;
}

std::shared_ptr<const je::HighlightRules> builtInRules(const QString& languageId) {
    return je::HighlightRules::forLanguage(languageId);
}

}  // namespace

class TestPlugins : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        // 不碰使用者的設定（外掛的停用清單就存在那裡）/ Keep away from the user's settings, where disabled plugins are stored.
        qputenv("JEDITOR_CONFIG_DIR", configDir_.path().toUtf8());
    }

    void manifestsAreParsedAndBrokenOnesRejected() {
        QString error;
        const auto info = je::parsePluginManifest(
            R"j({"id":"demo","name":"Demo","version":"1.2","languages":[{"id":"demo"}],
                "translations":[{"locale":"ja","name":"日本語","file":"ja.json"}],
                "colorSchemes":[{"name":"Night","file":"night.icls"}]})j",
            "C:/p/demo", false, &error);
        QVERIFY(info.has_value());
        QCOMPARE(info->name, QString("Demo"));
        QCOMPARE(info->translations.value(0).file, QString("C:/p/demo/ja.json"));
        QCOMPARE(info->translations.value(0).locale, QString("ja"));
        QCOMPARE(info->colorSchemes.value(0).name, QString("Night"));
        QVERIFY(!je::parsePluginManifest("{\"name\":\"x\"}", "C:/p", false, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!je::parsePluginManifest("not json", "C:/p", false, &error));
    }

    void userPluginsOverrideBuiltInsAndCanBeDisabled() {
        QTemporaryDir user;
        writeFile(user.filePath("json/plugin.json"),
                  R"j({"id":"json","name":"My JSON","languages":[{"id":"json","extensions":["json"],"lineComment":";;"}]})j");
        writeFile(user.filePath("extra/plugin.json"),
                  R"j({"id":"extra","languages":[{"id":"extra","extensions":["ext"],"filenames":["Extrafile"]}]})j");
        writeFile(user.filePath("broken/plugin.json"), "{");
        je::PluginRegistry registry;
        registry.scan({je::PluginRegistry::builtInPluginRoot()}, {user.path()}, {"extra"});
        QCOMPARE(registry.errors().size(), 1);
        int jsonCount = 0;
        for (const je::PluginInfo& plugin : registry.plugins()) {
            if (plugin.id == "json") {
                ++jsonCount;
                QVERIFY(!plugin.builtIn);
            }
            if (plugin.id == "extra") {
                QVERIFY(!plugin.enabled);
            }
        }
        QCOMPARE(jsonCount, 1);
        je::LanguageRegistry languages;
        languages.rebuild(registry.plugins());
        QCOMPARE(languages.byId("json")->lineComment, QString(";;"));
        QVERIFY(languages.byId("extra") == nullptr);
        QCOMPARE(languages.idForPath("C:/p/a.json"), QString("json"));
    }

    void builtInLanguagesAreFoundByExtensionAndFileName() {
        QCOMPARE(je::languageIdForPath("pkg/mod.py"), QString("python"));
        QCOMPARE(je::languageIdForPath("README.md"), QString("markdown"));
        QCOMPARE(je::languageIdForPath("C:/p/.gitignore"), QString("ignore"));
        QCOMPARE(je::languageIdForPath("C:/p/requirements.txt"), QString("pip-requirements"));
        QCOMPARE(je::languageIdForPath("C:/p/Dockerfile"), QString("dockerfile"));
        QCOMPARE(je::languageIdForPath("C:/p/pyproject.toml"), QString("toml"));
        QCOMPARE(je::languageIdForPath("C:/p/app.tsx"), QString("typescriptreact"));
        QVERIFY(je::languageIdForPath("C:/p/notes.txt").isEmpty());
        QVERIFY(je::defaultServerCandidates("rust").isEmpty());
        // 每個內建外掛的規則都要能編譯 / Every built-in plugin's rules must compile.
        for (const je::LanguageDefinition& language : je::LanguageRegistry::instance().languages()) {
            QStringList errors;
            je::HighlightRules::compile(language.highlight, &errors);
            QVERIFY2(errors.isEmpty(), qPrintable(language.id + ": " + errors.join(", ")));
        }
    }

    void openableExtensionsFollowTheLanguages() {
        const QStringList extensions = je::openableExtensions(je::LanguageRegistry::instance().languages());
        for (const char* wanted : {"md", "html", "htm", "py", "json", "toml", "yml", "ts", "css", "txt", "log", "gitignore", "editorconfig"}) {
            QVERIFY2(extensions.contains(QLatin1StringView(wanted)), wanted);
        }
        // 批次檔按兩下要能執行 / Batch files have to keep running on a double-click.
        QVERIFY(!extensions.contains("bat") && !extensions.contains("cmd"));
        // 只有點開頭的檔名才等於副檔名 / Only a name that starts with a dot counts as an extension.
        QVERIFY(!extensions.contains("requirements.txt") && !extensions.contains("eslintrc.json"));
        QVERIFY(std::is_sorted(extensions.cbegin(), extensions.cend()));

        je::LanguageDefinition plugin;
        plugin.extensions = {"kt", "d.ts", "a\\b", "", "md"};
        plugin.filenames = {".ktlint", "build.gradle"};
        QCOMPARE(je::openableExtensions({plugin}), QStringList({"diff", "env", "kt", "ktlint", "log", "md", "patch", "txt"}));
    }

    void markdownHeadingsAndFencesSpanLines() {
        const auto rules = builtInRules("markdown");
        QVERIFY(rules != nullptr);
        QCOMPARE(colour(*rules, "# Title").styles.first(), je::TokenStyle::Keyword);
        const Line fenceStart = colour(*rules, "```python");
        QVERIFY(fenceStart.state >= 0);
        const Line inside = colour(*rules, "# not a heading", fenceStart.state);
        QCOMPARE(inside.styles.first(), je::TokenStyle::String);
        QCOMPARE(inside.state, fenceStart.state);
        const Line fenceEnd = colour(*rules, "```", inside.state);
        QCOMPARE(fenceEnd.state, -1);
        const Line link = colour(*rules, "see [docs](a.md) and `code`");
        QCOMPARE(link.styles[5], je::TokenStyle::Function);
        QCOMPARE(link.styles[11], je::TokenStyle::Property);
        QCOMPARE(link.styles[22], je::TokenStyle::String);
    }

    void jsonKeysStringsAndNumbersDiffer() {
        const auto rules = builtInRules("json");
        const Line line = colour(*rules, "{\"name\": \"a\\\"b\", \"n\": -1.5e3, \"ok\": true}");
        QCOMPARE(line.styles[1], je::TokenStyle::Property);
        QCOMPARE(line.styles[10], je::TokenStyle::String);
        QCOMPARE(line.styles[23], je::TokenStyle::Number);
        QCOMPARE(line.styles[37], je::TokenStyle::ConstantBuiltin);
    }

    void tomlTablesKeysAndMultiLineStrings() {
        const auto rules = builtInRules("toml");
        QCOMPARE(colour(*rules, "[tool.ruff]").styles[1], je::TokenStyle::Type);
        const Line key = colour(*rules, "line-length = 120  # max");
        QCOMPARE(key.styles[0], je::TokenStyle::Property);
        QCOMPARE(key.styles[14], je::TokenStyle::Number);
        QCOMPARE(key.styles[20], je::TokenStyle::Comment);
        const Line open = colour(*rules, "text = \"\"\"first");
        QVERIFY(open.state >= 0);
        QCOMPARE(colour(*rules, "still \"\"\" done", open.state).styles[0], je::TokenStyle::String);
    }

    void keywordsWinOverCallsAndNeedWholeWords() {
        const auto rules = builtInRules("javascript");
        const Line line = colour(*rules, "if (x) iffy(y)");
        QCOMPARE(line.styles[0], je::TokenStyle::Keyword);
        QCOMPARE(line.styles[7], je::TokenStyle::Function);
        const auto shell = builtInRules("powershell");
        QCOMPARE(colour(*shell, "$a -EQ 1").styles[3], je::TokenStyle::Operator);
    }

    void grammarLibrariesThatCannotLoadAreReported() {
        QString error;
        QVERIFY(je::loadGrammarLibrary("C:/missing/grammar.dll", "tree_sitter_x", &error) == nullptr);
        QVERIFY(!error.isEmpty());
        error.clear();
        // 存在但沒有那個函式的 DLL / A DLL that exists but lacks the function.
        QVERIFY(je::loadGrammarLibrary("kernel32", "tree_sitter_nothing", &error) == nullptr);
        QVERIFY(!error.isEmpty());
        QVERIFY(je::grammarFor("markdown") == nullptr);
        QVERIFY(je::grammarFor("python") != nullptr);
    }

private:
    QTemporaryDir configDir_;
};

QTEST_GUILESS_MAIN(TestPlugins)
#include "test_plugins.moc"
