#include "core/EditorConfig.h"

#include <QFile>
#include <QHash>
#include <QTemporaryDir>
#include <QtTest>

class TestEditorConfig : public QObject {
    Q_OBJECT

private slots:
    void backgroundReaderRespectsLimitsAndCancellation() {
        QTemporaryDir dir;
        QFile file(dir.filePath(".editorconfig"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("root = true\n[*.txt]\nindent_size = 6\n");
        file.close();
        const auto path = dir.filePath("a.txt");
        QCOMPARE(je::readEditorConfig(path).indentSize, 6);
        const std::atomic_bool stop = true;
        QVERIFY(je::readEditorConfig(path, &stop).isEmpty());
        std::atomic_bool token = false;
        int reads = 0;
        const auto reader = [&](const QString&) {
            ++reads;
            token.store(true);
            return QStringLiteral("[*.txt]\nindent_size = 5\n");
        };
        QVERIFY(je::resolveEditorConfig(path, reader, &token).isEmpty());
        QCOMPARE(reads, 1);
        QVERIFY(file.open(QIODevice::Append));
        file.write(QByteArray(300 * 1024, '#'));
        file.close();
        QVERIFY(je::readEditorConfig(path).isEmpty());
        const QString longName(5000, 'a');
        QVERIFY(!je::editorConfigGlobMatches(longName, longName));
        QVERIFY(!je::editorConfigGlobMatches(QString("{a,b}").repeated(80), QString(80, 'a')));
    }

    void globsFollowTheEditorConfigRules() {
        using je::editorConfigGlobMatches;
        // 沒有 / 的樣式比對任何深度的檔名 / A pattern without / matches a file name at any depth.
        QVERIFY(editorConfigGlobMatches("*.py", "a.py"));
        QVERIFY(editorConfigGlobMatches("*.py", "src/deep/a.py"));
        QVERIFY(!editorConfigGlobMatches("*.py", "a.pyc"));
        QVERIFY(editorConfigGlobMatches("*", "src/x.txt"));
        // 有 / 的樣式相對於 .editorconfig 的資料夾 / With a /, relative to the .editorconfig's folder.
        QVERIFY(editorConfigGlobMatches("src/*.py", "src/a.py"));
        QVERIFY(!editorConfigGlobMatches("src/*.py", "src/sub/a.py"));
        QVERIFY(!editorConfigGlobMatches("src/*.py", "other/src/a.py"));
        QVERIFY(editorConfigGlobMatches("/src/**/*.py", "src/sub/deep/a.py"));
        QVERIFY(editorConfigGlobMatches("lib/**.js", "lib/a/b.js"));
        QVERIFY(editorConfigGlobMatches("a?c.txt", "abc.txt"));
        QVERIFY(!editorConfigGlobMatches("a?c.txt", "a/c.txt"));
        QVERIFY(editorConfigGlobMatches("[ab].txt", "b.txt"));
        QVERIFY(!editorConfigGlobMatches("[!ab].txt", "a.txt"));
        QVERIFY(editorConfigGlobMatches("[!ab].txt", "c.txt"));
        QVERIFY(editorConfigGlobMatches("*.{js,ts,vue}", "x/y.ts"));
        QVERIFY(!editorConfigGlobMatches("*.{js,ts}", "y.tsx"));
        QVERIFY(editorConfigGlobMatches("{package.json,.travis.yml}", "package.json"));
        QVERIFY(editorConfigGlobMatches("*.{a,{b,c}}", "x.c"));
        QVERIFY(editorConfigGlobMatches("file{3..12}.txt", "file10.txt"));
        QVERIFY(!editorConfigGlobMatches("file{3..12}.txt", "file2.txt"));
        QVERIFY(editorConfigGlobMatches("{single}.txt", "{single}.txt"));
        QVERIFY(editorConfigGlobMatches("a\\*b", "a*b"));
        QVERIFY(!editorConfigGlobMatches("a\\*b", "axb"));
        QVERIFY(editorConfigGlobMatches("Makefile", "build/Makefile"));
    }

    void nearerFilesWinAndRootStopsTheSearch() {
        // 絕對路徑在 Windows 有磁碟機代號，在 Linux 只從 / 開始
        // Absolute paths carry a drive letter on Windows and start at / elsewhere.
#ifdef Q_OS_WIN
        const QString drive = QStringLiteral("C:");
#else
        const QString drive;
#endif
        const QHash<QString, QString> files = {
            {drive + "/.editorconfig", "[*]\nindent_size = 8\n"},
            {drive + "/repo/.editorconfig", "root = true\n# comment\n[*]\nindent_style = space\nindent_size = 4\nend_of_line = lf\n"
                                            "[*.{yml,yaml}]\nindent_size = 2\n[Makefile]\nindent_style = tab\n"},
            {drive + "/repo/sub/.editorconfig", "[*.py]\nindent_size = 2\nmax_line_length = 100\ncharset = utf-8-bom\n"
                                                "trim_trailing_whitespace = TRUE\ninsert_final_newline = false\n"},
        };
        const je::ConfigReader read = [&files](const QString& path) -> std::optional<QString> {
            return files.contains(path) ? std::optional<QString>(files.value(path)) : std::nullopt;
        };
        QHash<QString, QString> props = je::resolveEditorConfig(drive + "/repo/sub/a.py", read);
        QCOMPARE(props.value("indent_size"), QString("2"));
        QCOMPARE(props.value("end_of_line"), QString("lf"));
        const je::EditorConfigRules rules = je::editorConfigRules(props);
        QCOMPARE(rules.useTabs, std::optional<bool>(false));
        QCOMPARE(rules.indentSize, 2);
        QCOMPARE(rules.tabWidth, 2);
        QCOMPARE(rules.lineSeparator, QString("\n"));
        QCOMPARE(rules.encoding, QString("UTF-8 BOM"));
        QCOMPARE(rules.trimTrailingWhitespace, std::optional<bool>(true));
        QCOMPARE(rules.insertFinalNewline, std::optional<bool>(false));
        QCOMPARE(rules.maxLineLength, 100);
        QCOMPARE(je::resolveEditorConfig(drive + "/repo/ci.yaml", read).value("indent_size"), QString("2"));
        QCOMPARE(je::editorConfigRules(je::resolveEditorConfig(drive + "/repo/Makefile", read)).useTabs, std::optional<bool>(true));
        // root = true 擋住上層的 indent_size = 8 / root = true keeps out the parent's indent_size = 8.
        QCOMPARE(je::resolveEditorConfig(drive + "/repo/x.txt", read).value("indent_size"), QString("4"));
        QCOMPARE(je::resolveEditorConfig(drive + "/elsewhere/x.txt", read).value("indent_size"), QString("8"));
        QVERIFY(je::editorConfigRules({}).isEmpty());
    }

    void tabsWithoutAnIndentSizeUseTheTabWidth() {
        const je::EditorConfigRules rules = je::editorConfigRules({{"indent_style", "tab"}, {"tab_width", "8"}});
        QCOMPARE(rules.indentSize, 8);
        const je::EditorConfigRules tab = je::editorConfigRules({{"indent_size", "tab"}, {"tab_width", "3"}});
        QCOMPARE(tab.indentSize, 3);
        QCOMPARE(je::editorConfigRules({{"max_line_length", "off"}}).maxLineLength, 0);
        QCOMPARE(je::editorConfigRules({{"end_of_line", "crlf"}}).lineSeparator, QString("\r\n"));
    }
};

QTEST_GUILESS_MAIN(TestEditorConfig)
#include "test_editor_config.moc"
