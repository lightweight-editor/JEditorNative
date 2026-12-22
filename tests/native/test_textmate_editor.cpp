#include "TextMateFixtures.h"
#include "core/LanguageRegistry.h"
#include "ui/CodeEditor.h"
#include "ui/Theme.h"

#include <QFile>
#include <QJsonArray>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <QtTest>

namespace {

// 條件成立就立刻繼續；上限放寬，電腦忙碌時才不會誤報
// Waits end as soon as the condition holds; the limit is generous so that a busy computer is not reported as a failure.
constexpr int kTimeoutMs = 30000;

void writeFile(const QString& path, const QByteArray& data) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), data.size());
}

QColor colour(const je::CodeEditor& editor, int line, int column) {
    const auto block = editor.document()->findBlockByNumber(line);
    if (block.isValid()) {
        const auto ranges = block.layout()->formats();
        for (const auto& range : ranges) {
            if (column >= range.start && column < range.start + range.length) {
                return range.format.foreground().color();
            }
        }
    }
    return {};
}

QColor themeColour(je::TokenStyle style) {
    return je::currentTheme().tokens.at(static_cast<std::size_t>(style)).foreground().color();
}

je::PluginInfo pluginWithGrammar(const QString& path, const QString& file) {
    je::PluginInfo plugin;
    plugin.id = "jnotes";
    plugin.directory = path;
    plugin.languages = QJsonArray{QJsonObject{{"id", "jnotes"}, {"extensions", QJsonArray{"jn"}}, {"textMate", file}}};
    return plugin;
}

}  // namespace

class TestTextMateEditor : public QObject {
    Q_OBJECT

private slots:
    void cleanup() {
        je::LanguageRegistry::instance().rebuild(je::PluginRegistry::instance().plugins());
    }

    void languageLoadsRelativeGrammarAndDiscardsObsoleteEdits() {
        QTemporaryDir dir;
        writeFile(dir.filePath("notes.tmLanguage.json"), kJson);
        writeFile(dir.filePath("test.jn"), "let 42\nlet\n");
        auto& languages = je::LanguageRegistry::instance();
        languages.rebuild({pluginWithGrammar(dir.path(), "notes.tmLanguage.json")});
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(dir.filePath("test.jn"), nullptr));
        QCOMPARE(editor.languageId(), QString("jnotes"));
        QTRY_COMPARE_WITH_TIMEOUT(colour(editor, 0, 0), themeColour(je::TokenStyle::Keyword), kTimeoutMs);
        QCOMPARE(colour(editor, 0, 4), themeColour(je::TokenStyle::Number));
        editor.insertPlainText("/* ");
        editor.undo();
        editor.insertPlainText("/* x ");
        QTRY_COMPARE_WITH_TIMEOUT(colour(editor, 1, 1), themeColour(je::TokenStyle::Comment), kTimeoutMs);
        editor.undo();
        QTRY_COMPARE_WITH_TIMEOUT(colour(editor, 1, 0), themeColour(je::TokenStyle::Keyword), kTimeoutMs);
        QCOMPARE(editor.currentText(), QString("let 42\nlet\n"));
    }

    void changingLanguageReplacesQueuedResultsAndUsesTheActiveTheme() {
        QTemporaryDir dir;
        writeFile(dir.filePath("notes.tmLanguage"), kXml);
        auto& languages = je::LanguageRegistry::instance();
        languages.rebuild({pluginWithGrammar(dir.path(), "notes.tmLanguage")});
        auto& manager = je::ThemeManager::instance();
        const auto reset = qScopeGuard([&manager, original = manager.uiThemeId()] { manager.setUiTheme(original); });
        je::CodeEditor editor;
        editor.setLanguage("jnotes");
        editor.setPlainText(QString("func test\n").repeated(4000));
        editor.setLanguage("text");
        editor.setLanguage("jnotes");
        editor.setPlainText("func foo\n");
        QTRY_COMPARE_WITH_TIMEOUT(colour(editor, 0, 6), themeColour(je::TokenStyle::Function), kTimeoutMs);
        manager.setUiTheme("light");
        QTRY_COMPARE_WITH_TIMEOUT(colour(editor, 0, 6), themeColour(je::TokenStyle::Function), kTimeoutMs);
        editor.setLanguage("text");
        QTRY_VERIFY_WITH_TIMEOUT(!colour(editor, 0, 6).isValid(), kTimeoutMs);
    }

    void rehighlightingYieldsBetweenBlocksAndDoesNotMarkTheFileModified() {
        je::CodeEditor editor;
        editor.setLanguage("json");
        editor.setPlainText("1");
        QTRY_COMPARE_WITH_TIMEOUT(colour(editor, 0, 0), themeColour(je::TokenStyle::Number), kTimeoutMs);
        constexpr int lines = 4000;
        editor.setPlainText(QString("1\n").repeated(lines));
        QVERIFY(!colour(editor, lines - 1, 0).isValid());
        bool yielded = false;
        QTimer pulse;
        connect(&pulse, &QTimer::timeout, &editor, [&] {
            if (colour(editor, 0, 0).isValid() && !colour(editor, lines - 1, 0).isValid()) {
                yielded = true;
            }
        });
        pulse.start(0);
        QTRY_COMPARE_WITH_TIMEOUT(colour(editor, lines - 1, 0), themeColour(je::TokenStyle::Number), kTimeoutMs);
        QVERIFY(yielded);
        QVERIFY(!editor.document()->isModified());
    }

    void grammarFilesCannotEscapeThePluginDirectory() {
        const auto bad = je::parseLanguages(pluginWithGrammar("private", "../outside.tmLanguage"));
        QCOMPARE(bad.size(), 1);
        QVERIFY(bad.first().textMate.file.isEmpty());
    }

    void originalRegexRulesStillColourUnsavedDocuments() {
        je::CodeEditor editor;
        editor.setLanguage("json");
        editor.setPlainText("[1, 2]");
        QTRY_COMPARE_WITH_TIMEOUT(colour(editor, 0, 1), themeColour(je::TokenStyle::Number), kTimeoutMs);
        editor.setPlainText("[\"text\"]");
        QTRY_COMPARE_WITH_TIMEOUT(colour(editor, 0, 2), themeColour(je::TokenStyle::String), kTimeoutMs);
    }
};

QTEST_MAIN(TestTextMateEditor)
#include "test_textmate_editor.moc"
