#include "core/RunAnything.h"

#include <QProcess>
#include <QtTest>

#include <algorithm>

namespace {

using Kind = je::RunAnythingSuggestion::Kind;

je::RunAnythingInputs sampleInputs() {
    je::RunAnythingInputs inputs;
    inputs.configurations = {{"serve", "module"}, {"run tests", "pytest"}, {"tests", "pytest"}};
    inputs.recents = {"python -m http.server 8000", "pip install requests"};
    inputs.pythonFiles = {"src/main.py", "pkg/__init__.py", "pkg/__main__.py", "pkg/server.py",
                          "tests/test_app.py", "my-dir/x.py", "my dir/a.py"};
    return inputs;
}

QStringList texts(const QList<je::RunAnythingSuggestion>& suggestions) {
    QStringList result;
    for (const auto& suggestion : suggestions) {
        result.append(suggestion.text);
    }
    return result;
}

bool contains(const QList<je::RunAnythingSuggestion>& suggestions, Kind kind, const QString& text) {
    return std::any_of(suggestions.cbegin(), suggestions.cend(),
                       [&](const je::RunAnythingSuggestion& s) { return s.kind == kind && s.text == text; });
}

}  // namespace

class TestRunAnything : public QObject {
    Q_OBJECT

private slots:
    void pythonScriptsKeepOptionsAndArguments() {
        const auto command = je::parseRunAnything("  python -u -X utf8 main.py --fast \"two words\"  ");
        QCOMPARE(command.kind, je::RunAnythingCommand::Kind::Python);
        QCOMPARE(command.config.kind, je::RunConfig::Kind::Script);
        QCOMPARE(command.config.name, QString("python -u -X utf8 main.py --fast \"two words\""));
        QCOMPARE(command.config.target, QString("main.py"));
        QCOMPARE(QProcess::splitCommand(command.config.interpreterOptions), QStringList({"-u", "-X", "utf8"}));
        QCOMPARE(QProcess::splitCommand(command.config.parameters), QStringList({"--fast", "two words"}));

        const auto bare = je::parseRunAnything("tools/build.py release");
        QCOMPARE(bare.kind, je::RunAnythingCommand::Kind::Python);
        QCOMPARE(bare.config.kind, je::RunConfig::Kind::Script);
        QCOMPARE(bare.config.target, QString("tools/build.py"));
        QCOMPARE(bare.config.parameters, QString("release"));

        // py 啟動器的版本選擇不是直譯器選項 / The py launcher's version selector is not an interpreter option.
        const auto launcher = je::parseRunAnything("py -3.12 app.py");
        QCOMPARE(launcher.config.target, QString("app.py"));
        QVERIFY(launcher.config.interpreterOptions.isEmpty());
    }

    void modulesPipAndPytestUseTheProjectInterpreter() {
        const auto module = je::parseRunAnything("python3 -m http.server 8000");
        QCOMPARE(module.kind, je::RunAnythingCommand::Kind::Python);
        QCOMPARE(module.config.kind, je::RunConfig::Kind::Module);
        QCOMPARE(module.config.target, QString("http.server"));
        QCOMPARE(module.config.parameters, QString("8000"));

        const auto pip = je::parseRunAnything("pip install requests");
        QCOMPARE(pip.config.kind, je::RunConfig::Kind::Module);
        QCOMPARE(pip.config.target, QString("pip"));
        QCOMPARE(pip.config.parameters, QString("install requests"));

        const auto pytest = je::parseRunAnything("pytest tests/test_app.py -k smoke");
        QCOMPARE(pytest.config.kind, je::RunConfig::Kind::Pytest);
        QCOMPARE(pytest.config.target, QString("tests/test_app.py"));
        QCOMPARE(pytest.config.parameters, QString("-k smoke"));

        const auto viaModule = je::parseRunAnything("python -m pytest -x");
        QCOMPARE(viaModule.config.kind, je::RunConfig::Kind::Pytest);
        QVERIFY(viaModule.config.target.isEmpty());
        QCOMPARE(viaModule.config.parameters, QString("-x"));

        QCOMPARE(je::parseRunAnything("pytest").config.kind, je::RunConfig::Kind::Pytest);
    }

    void inlineCodeAndOtherProgramsAreNotConfigurations() {
        const auto code = je::parseRunAnything("python -c \"print(1 + 1)\"");
        QCOMPARE(code.kind, je::RunAnythingCommand::Kind::Interpreter);
        QCOMPARE(code.arguments, QStringList({"-c", "print(1 + 1)"}));
        QCOMPARE(je::parseRunAnything("python").kind, je::RunAnythingCommand::Kind::Interpreter);

        const auto npm = je::parseRunAnything("npm run build");
        QCOMPARE(npm.kind, je::RunAnythingCommand::Kind::External);
        QCOMPARE(npm.program, QString("npm"));
        QCOMPARE(npm.arguments, QStringList({"run", "build"}));
        QCOMPARE(je::parseRunAnything("uv add httpx").program, QString("uv"));
        QCOMPARE(je::parseRunAnything("   ").kind, je::RunAnythingCommand::Kind::Invalid);
    }

    void joinedArgumentsSplitBackUnchanged() {
        const QStringList arguments{"plain", "two words", "x\"y", "\"lead", "trail\"", "with \"both\" here", "tab\there"};
        QCOMPARE(QProcess::splitCommand(je::joinCommandLine(arguments)), arguments);
        QCOMPARE(je::joinCommandLine({"a", "b"}), QString("a b"));
    }

    void anEmptyQueryListsRecentsConfigurationsAndTemplates() {
        const auto suggestions = je::runAnythingSuggestions({}, sampleInputs());
        QCOMPARE(suggestions.at(0), (je::RunAnythingSuggestion{Kind::Recent, "python -m http.server 8000", {}}));
        QCOMPARE(suggestions.at(2), (je::RunAnythingSuggestion{Kind::Configuration, "serve", "module"}));
        QVERIFY(contains(suggestions, Kind::Template, "pip install "));
        // 沒有 package.json 的 scripts 就不提 npm run / No npm run without package.json scripts.
        QVERIFY(!texts(suggestions).contains("npm run "));
    }

    void typedTextMatchesConfigurationsRecentsAndEndsWithTheCommand() {
        const auto suggestions = je::runAnythingSuggestions("serv", sampleInputs());
        QCOMPARE(suggestions.first(), (je::RunAnythingSuggestion{Kind::Configuration, "serve", "module"}));
        QVERIFY(contains(suggestions, Kind::Recent, "python -m http.server 8000"));
        QCOMPARE(suggestions.last(), (je::RunAnythingSuggestion{Kind::Command, "serv", {}}));

        // 名稱完全相同的設定排第一 / An exact name comes first.
        const auto exact = je::runAnythingSuggestions("tests", sampleInputs());
        QCOMPARE(exact.at(0).text, QString("tests"));
        QCOMPARE(exact.at(1).text, QString("run tests"));
        // 設定名稱和同名指令都保留 / A configuration and a command of the same text are both kept.
        QVERIFY(contains(exact, Kind::Command, "tests"));
    }

    void prefixesCompleteFilesModulesTestsAndScripts() {
        auto inputs = sampleInputs();
        inputs.npmScripts = {"build", "lint"};
        QVERIFY(contains(je::runAnythingSuggestions("python ma", inputs), Kind::File, "python src/main.py"));
        QVERIFY(contains(je::runAnythingSuggestions("python a.p", inputs), Kind::File, "python \"my dir/a.py\""));
        QVERIFY(contains(je::runAnythingSuggestions("main", inputs), Kind::File, "src/main.py"));
        const auto modules = je::runAnythingSuggestions("python -m pk", inputs);
        QVERIFY(contains(modules, Kind::Module, "python -m pkg"));
        QVERIFY(contains(modules, Kind::Module, "python -m pkg.server"));
        const auto tests = je::runAnythingSuggestions("pytest te", inputs);
        QVERIFY(contains(tests, Kind::Test, "pytest tests"));
        QVERIFY(contains(tests, Kind::Test, "pytest tests/test_app.py"));
        QVERIFY(contains(je::runAnythingSuggestions("npm run b", inputs), Kind::NpmScript, "npm run build"));
        QVERIFY(contains(je::runAnythingSuggestions("pi", inputs), Kind::Template, "pip install "));
        QVERIFY(contains(je::runAnythingSuggestions("np", inputs), Kind::Template, "npm run "));
        // 已經在打參數時不補完 / No completion once arguments are being typed.
        const auto typing = je::runAnythingSuggestions("python main.py --x", inputs);
        QCOMPARE(typing.size(), 1);
        QCOMPARE(typing.first().kind, Kind::Command);
        QCOMPARE(je::runAnythingSuggestions("python ", inputs, 3).size(), 3);
    }

    void modulesComeFromImportablePaths() {
        QCOMPARE(je::pythonModules({"src/main.py", "pkg/__init__.py", "pkg/__main__.py", "pkg/server.py", "my-dir/x.py",
                                    "pkg/server.py"}),
                 QStringList({"src.main", "pkg", "pkg.server"}));
    }

    void recentsAreUniqueNewestFirstAndCapped() {
        QStringList recents{"b", "a"};
        recents = je::pushRunAnythingRecent(recents, "  a ");
        QCOMPARE(recents, QStringList({"a", "b"}));
        QCOMPARE(je::pushRunAnythingRecent(recents, "   "), recents);
        for (int i = 0; i < je::kRunAnythingRecentLimit + 5; ++i) {
            recents = je::pushRunAnythingRecent(recents, QString::number(i));
        }
        QCOMPARE(recents.size(), je::kRunAnythingRecentLimit);
        QCOMPARE(recents.first(), QString::number(je::kRunAnythingRecentLimit + 4));
    }

    void npmScriptsAreReadFromPackageJson() {
        QCOMPARE(je::npmScriptNames("{\"name\": \"x\", \"scripts\": {\"test\": \"jest\", \"build\": \"tsc\"}}"),
                 QStringList({"build", "test"}));
        QVERIFY(je::npmScriptNames("not json").isEmpty());
        QVERIFY(je::npmScriptNames("{\"name\": \"x\"}").isEmpty());
    }

    void twoQuickTapsTrigger() {
        je::DoubleTapDetector detector(400);
        detector.press(0);
        detector.press(0);  // 同一事件沿父元件再送一次 / The same event again, propagated to a parent.
        QVERIFY(!detector.release(50));
        QVERIFY(!detector.release(50));
        detector.press(100);
        QVERIFY(detector.release(150));
        // 第三下重新開始 / A third tap starts over.
        detector.press(200);
        QVERIFY(!detector.release(250));
    }

    void losingAReleaseDuringAnInterruptionDoesNotSwallowTheNextTap() {
        je::DoubleTapDetector detector(400);
        detector.press(0);
        detector.interrupt();
        detector.press(1000);
        QVERIFY(!detector.release(1050));
        detector.press(1100);
        QVERIFY(detector.release(1150));
    }

    void otherKeysSlowTapsAndLongHoldsDoNotTrigger() {
        je::DoubleTapDetector detector(400);
        detector.press(0);
        detector.release(50);
        detector.press(100);
        detector.interrupt();  // Ctrl+C
        QVERIFY(!detector.release(150));

        detector.press(1000);
        detector.release(1050);
        detector.press(2000);
        QVERIFY(!detector.release(2050));  // 太慢 / Too slow.
        detector.press(2100);
        QVERIFY(detector.release(2150));

        detector.press(3000);
        QVERIFY(!detector.release(3500));  // 按住太久 / Held too long.
        detector.press(3600);
        QVERIFY(!detector.release(3650));

        detector.press(5000);
        detector.release(5050);
        detector.interrupt();  // 中間點了滑鼠 / A mouse click in between.
        detector.press(5100);
        QVERIFY(!detector.release(5150));
    }
};

QTEST_GUILESS_MAIN(TestRunAnything)
#include "test_run_anything.moc"
