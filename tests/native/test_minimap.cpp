// Minimap：版面計算、在編輯器右邊佔一欄，以及點擊時捲動。
// The minimap: its layout arithmetic, the column it takes right of the text, and scrolling on a click.

#include "core/MinimapLayout.h"
#include "ui/CodeEditor.h"
#include "ui/Minimap.h"

#include <QScrollBar>
#include <QtTest>

using namespace je;

class TestMinimap : public QObject {
    Q_OBJECT

private slots:
    void layoutScalesLinesAndBars() {
        QCOMPARE(minimap::pixelsPerLine(10, 300, 3), 3.0);
        QCOMPARE(minimap::pixelsPerLine(1000, 500, 3), 0.5);
        QCOMPARE(minimap::pixelsPerLine(0, 500, 3), 3.0);
        QCOMPARE(minimap::lineAt(9, 10, 3.0), 3);
        QCOMPARE(minimap::lineAt(499, 1000, 0.5), 998);
        QCOMPARE(minimap::lineAt(5000, 10, 3.0), 9);
        QCOMPARE(minimap::lineAt(-4, 10, 3.0), 0);
        QCOMPARE(minimap::topOf(4, 0.5), 2);
        const minimap::Bar indented = minimap::barFor("    return x  ", 4);
        QCOMPARE(indented.start, 4);
        QCOMPARE(indented.end, 12);
        const minimap::Bar tabbed = minimap::barFor("\tx", 4);
        QCOMPARE(tabbed.start, 4);
        QCOMPARE(tabbed.end, 5);
        QCOMPARE(minimap::barFor("   ", 4).end, 0);
    }

    void itTakesAColumnAndScrollsOnAClick() {
        CodeEditor editor;
        QStringList lines;
        for (int line = 0; line < 2000; ++line) {
            lines.append(QStringLiteral("    value_%1 = %1").arg(line));
        }
        editor.setPlainText(lines.join(u'\n'));
        editor.resize(800, 400);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        const int textWidth = editor.viewport()->width();
        auto* map = new Minimap(&editor);
        QTRY_VERIFY(map->isVisible());
        QCOMPARE(map->width(), map->sizeHint().width());
        QTRY_COMPARE(editor.viewport()->width(), textWidth - map->width());
        QCOMPARE(map->geometry().left(), editor.viewport()->geometry().right() + 1);

        QCOMPARE(editor.verticalScrollBar()->value(), 0);
        QTest::mouseClick(map, Qt::LeftButton, {}, QPoint(map->width() / 2, map->height() - 1));
        QVERIFY(editor.verticalScrollBar()->value() > 1000);
        QVERIFY(map->lineAtY(map->height() - 1) > 1990);

        // 拿掉後文字區恢復原寬 / Removed, the text area gets its width back.
        editor.setRightPanel(nullptr);
        delete map;
        QTRY_COMPARE(editor.viewport()->width(), textWidth);
    }
};

QTEST_MAIN(TestMinimap)
#include "test_minimap.moc"
