#include "ui/CodeEditor.h"
#include "ui/Theme.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QtTest>

namespace {

// 放在命名空間層級：moc 不擅長解析函式裡帶大括號的原始字串
// Kept at namespace scope: moc does not cope well with raw strings holding braces inside functions.
const char kCustomScheme[] = "{\"name\": \"Custom\", \"parent\": \"dark\", \"colors\": {\"editorBackground\": \"#123456\"}}";

}  // namespace

class TestTheme : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        // 設定寫到暫存資料夾，不碰使用者的設定檔 / Settings go to a scratch folder, never the user's file.
        QVERIFY(configDir_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", configDir_.path().toUtf8());
    }

    void featherPairsTheDefaultPaletteWithDarkSyntax() {
        auto& manager = je::ThemeManager::instance();
        QCOMPARE(manager.uiThemeId(), QString("feather"));
        QCOMPARE(manager.effectiveSchemeId(), QString("github-dark"));
        QCOMPARE(QApplication::palette().color(QPalette::Link), QColor(0x58, 0xe1, 0xc1));
        QCOMPARE(manager.theme().editorBackground, QColor(0x0d, 0x11, 0x17));
    }

    void switchingTheThemeRecoloursAnOpenEditor() {
        je::ThemeManager& manager = je::ThemeManager::instance();
        manager.setUiTheme("islands-dark");
        manager.setColorScheme(QString());
        QTemporaryDir dir;
        const QString path = dir.filePath("a.py");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("def f():\n    return 1\n");
        file.close();
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QCOMPARE(editor.palette().color(QPalette::Base), QColor(0x19, 0x1a, 0x1c));
        const auto keywordColour = [&editor] {
            const QList<QTextLayout::FormatRange> formats = editor.document()->firstBlock().layout()->formats();
            return formats.isEmpty() ? QColor() : formats.first().format.foreground().color();
        };
        QTRY_COMPARE(keywordColour(), QColor(0xcf, 0x8e, 0x6d));

        QSignalSpy changed(&manager, &je::ThemeManager::themeChanged);
        manager.setUiTheme("light");
        QCOMPARE(changed.size(), 1);
        QCOMPARE(editor.palette().color(QPalette::Base), QColor(Qt::white));
        QTRY_COMPARE(keywordColour(), QColor(0x00, 0x33, 0xb3));
        QCOMPARE(QApplication::palette().color(QPalette::Window), QColor(0xf7, 0xf8, 0xfa));

        // 明確選的配色優先於主題的預設 / An explicitly chosen scheme wins over the theme's default.
        manager.setColorScheme("monokai");
        QCOMPARE(editor.palette().color(QPalette::Base), QColor(0x27, 0x28, 0x22));
        QCOMPARE(je::currentTheme().windowBackground, QColor(0xf7, 0xf8, 0xfa));
        manager.setColorScheme(QString());
        manager.setUiTheme("islands-dark");
    }

    void zoomChangesEveryEditorsFont() {
        je::ThemeManager& manager = je::ThemeManager::instance();
        je::CodeEditor editor;
        const int before = editor.font().pointSize();
        manager.zoomIn();
        QCOMPARE(editor.font().pointSize(), before + 1);
        manager.resetZoom();
        QCOMPARE(editor.font().pointSize(), before);
    }

    void importedSchemesAreListedAndSelectable() {
        QTemporaryDir dir;
        const QString path = dir.filePath("Custom.json");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(kCustomScheme);
        file.close();
        je::ThemeManager& manager = je::ThemeManager::instance();
        QString error;
        QString id;
        manager.importColorScheme(path, this, [&id, &error](const QString& imported, const QString& reason) {
            id = imported;
            error = reason;
        });
        QVERIFY(id.isEmpty());
        QTRY_VERIFY(!id.isEmpty() || !error.isEmpty());
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        QVERIFY(QFile::exists(je::ThemeManager::userSchemeDirectory() + "/Custom.json"));
        manager.setColorScheme(id);
        QCOMPARE(je::currentTheme().editorBackground, QColor(0x12, 0x34, 0x56));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("broken");
        file.close();
        manager.importColorScheme(path, this, [&error](const QString& imported, const QString& reason) {
            QVERIFY(imported.isEmpty());
            error = reason;
        });
        QTRY_VERIFY(!error.isEmpty());
        QFile previous(je::ThemeManager::userSchemeDirectory() + "/Custom.json");
        QVERIFY(previous.open(QIODevice::ReadOnly));
        QCOMPARE(previous.readAll(), QByteArray(kCustomScheme));
        manager.setColorScheme(QString());
    }

private:
    QTemporaryDir configDir_;
};

QTEST_MAIN(TestTheme)
#include "test_theme.moc"
