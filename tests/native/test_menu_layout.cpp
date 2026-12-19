// 主視窗選單的版面規則：每一層選單的項目不能太多，長的要分進子選單；也列出整棵樹方便檢查。
// The main window's menu layout rules: no menu level may hold too many items, so long ones move into
// submenus; the whole tree is also printed for review.

#include "ui/MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QMenuBar>
#include <QtTest>

namespace {

// 一層選單最多幾個可點的項目（不含分隔線）/ The most clickable items one menu level may hold (separators excluded).
constexpr int kMaxItemsPerMenu = 20;

int visibleItems(const QMenu* menu) {
    int count = 0;
    for (const QAction* action : menu->actions()) {
        if (!action->isSeparator() && action->isVisible()) {
            ++count;
        }
    }
    return count;
}

void collect(const QMenu* menu, const QString& path, QStringList& tree, QStringList& tooLong) {
    const int items = visibleItems(menu);
    tree.append(QStringLiteral("%1 (%2)").arg(path).arg(items));
    if (qEnvironmentVariableIsSet("JEDITOR_MENU_ITEMS")) {
        for (const QAction* action : menu->actions()) {
            if (action->isVisible()) {
                tree.append(QStringLiteral("    ") + (action->isSeparator() ? QStringLiteral("----") : action->text().remove(u'&')));
            }
        }
    }
    if (items > kMaxItemsPerMenu) {
        tooLong.append(QStringLiteral("%1 has %2 items").arg(path).arg(items));
    }
    for (const QAction* action : menu->actions()) {
        if (action->menu() != nullptr && action->isVisible()) {
            collect(action->menu(), path + QStringLiteral(" > ") + action->text().remove(u'&'), tree, tooLong);
        }
    }
}

}  // namespace

class TestMenuLayout : public QObject {
    Q_OBJECT

private slots:
    void everyMenuStaysShort() {
        je::MainWindow window;
        QStringList tree;
        QStringList tooLong;
        for (const QAction* action : window.menuBar()->actions()) {
            if (action->menu() != nullptr) {
                collect(action->menu(), action->text().remove(u'&'), tree, tooLong);
            }
        }
        qInfo().noquote() << "\n" + tree.join(u'\n');
        QVERIFY2(tooLong.isEmpty(), qPrintable(tooLong.join(QStringLiteral("; "))));
    }
};

QTEST_MAIN(TestMenuLayout)
#include "test_menu_layout.moc"
