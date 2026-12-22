#include "core/FileKinds.h"
#include "core/UiTones.h"

#include <QtTest>

using je::FileKind;

class TestUiTones : public QObject {
    Q_OBJECT

private slots:
    void contrastFollowsTheWcagScale() {
        QCOMPARE(qRound(je::contrastRatio(0x000000, 0xffffff)), 21);
        QCOMPARE(qRound(je::contrastRatio(0x123456, 0x123456)), 1);
        QCOMPARE(je::mixColors(0x000000, 0xffffff, 0.0), 0x000000u);
        QCOMPARE(je::mixColors(0x000000, 0xffffff, 1.0), 0xffffffu);
        QCOMPARE(je::mixColors(0x000000, 0x204060, 0.5), 0x102030u);
        // 已經夠清楚的顏色保持原樣 / A colour that is already legible stays as it is.
        QCOMPARE(je::readableOn(0x58e1c1, 0x111a27, 4.5), 0x58e1c1u);
    }

    void everyBuiltInThemeStaysLegible_data() {
        QTest::addColumn<int>("index");
        const auto catalog = je::builtinAppearance();
        for (int i = 0; i < catalog.themes.size(); ++i) {
            QTest::newRow(qPrintable(catalog.themes[i].id)) << i;
        }
    }

    void everyBuiltInThemeStaysLegible() {
        QFETCH(int, index);
        const je::UiPalette palette = je::builtinAppearance().themes[index];
        const je::UiTones tones = je::uiTones(palette);
        // 文字用的顏色要 4.5，圖形要 3（WCAG AA）/ Text colours need 4.5 and graphics 3 (WCAG AA).
        for (const quint32 background : {palette.window, palette.panel}) {
            QVERIFY(je::contrastRatio(tones.link, background) >= 4.5);
            QVERIFY(je::contrastRatio(tones.error, background) >= 4.5);
            QVERIFY(je::contrastRatio(tones.success, background) >= 3.0);
            QVERIFY(je::contrastRatio(tones.warning, background) >= 3.0);
        }
        QVERIFY(je::contrastRatio(tones.outline, palette.panel) >= 3.0);
        QVERIFY(je::contrastRatio(tones.accentText, palette.accent) >= 4.0);
        QVERIFY(je::contrastRatio(palette.foreground, tones.raised) >= 4.5);
        QVERIFY(je::contrastRatio(tones.selectionText, palette.selection) >= 4.5);
        QVERIFY(tones.border != palette.window);
        QVERIFY(tones.hover != palette.panel);
    }

    void fileKindsComeFromNamesAndSuffixes_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<FileKind>("kind");
        QTest::newRow("python") << "app/server.py" << FileKind::Python;
        QTest::newRow("test") << "tests/test_server.py" << FileKind::PythonTest;
        QTest::newRow("conftest") << "conftest.py" << FileKind::PythonTest;
        QTest::newRow("upper case") << "PHOTO.PNG" << FileKind::Image;
        QTest::newRow("whole name wins") << "package-lock.json" << FileKind::Lock;
        QTest::newRow("dockerfile") << "Dockerfile" << FileKind::Docker;
        QTest::newRow("dot file") << ".gitignore" << FileKind::Git;
        QTest::newRow("toml") << "pyproject.toml" << FileKind::Config;
        QTest::newRow("unknown") << "data.xyz" << FileKind::Generic;
        QTest::newRow("no suffix") << "py" << FileKind::Generic;
        QTest::newRow("empty") << "" << FileKind::Generic;
    }

    void fileKindsComeFromNamesAndSuffixes() {
        QFETCH(QString, name);
        QFETCH(FileKind, kind);
        QCOMPARE(je::fileKind(name), kind);
    }
};

QTEST_GUILESS_MAIN(TestUiTones)
#include "test_ui_tones.moc"
