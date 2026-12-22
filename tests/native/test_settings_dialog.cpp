// 設定對話框的清單：分類標題、依頁內選項文字搜尋，以及切換頁面
// The settings dialog's list: category headings, searching by the option texts inside pages, and switching pages.

#include "core/KeymapShortcuts.h"
#include "ui/SettingsDialog.h"

#include <QAction>

#include <QCheckBox>
#include <QLabel>
#include <QListWidget>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtTest>

namespace {

class FakePage final : public je::SettingsPage {
public:
    FakePage(QString title, const QString& option) : title_(std::move(title)) {
        auto* layout = new QVBoxLayout(this);
        layout->addWidget(new QCheckBox(option, this));
    }
    QString title() const override { return title_; }
    void apply() override {}

private:
    QString title_;
};

QStringList visibleRows(const QListWidget* list) {
    QStringList rows;
    for (int row = 0; row < list->count(); ++row) {
        if (!list->item(row)->isHidden()) {
            rows.append(list->item(row)->text().trimmed());
        }
    }
    return rows;
}

}  // namespace

class TestSettingsDialog : public QObject {
    Q_OBJECT

private slots:
    void pagesAreGroupedAndSearchedByTheirOptions() {
        je::SettingsDialog dialog;
        auto* general = new FakePage("General", "Reopen the last project");
        auto* appearance = new FakePage("Appearance", "Use the system theme");
        auto* keymap = new FakePage("Keymap", "Show conflicts");
        auto* editor = new FakePage("Editor View", "Show whitespace characters");
        dialog.addPage(general, "Appearance & Behavior");
        dialog.addPage(appearance, "Appearance & Behavior");
        dialog.addPage(keymap);
        dialog.addPage(editor, "Editor");
        auto* list = dialog.findChild<QListWidget*>();
        auto* stack = dialog.findChild<QStackedWidget*>();
        QVERIFY(list && stack);
        QCOMPARE(visibleRows(list), QStringList({"Appearance & Behavior", "General", "Appearance", "Keymap", "Editor",
                                                 "Editor View"}));
        // 標題不能選 / Headings cannot be selected.
        QCOMPARE(list->item(0)->flags(), Qt::NoItemFlags);
        QCOMPARE(stack->currentWidget(), general);

        // 依頁內選項找到頁面，連同它的分類標題 / A page is found by an option inside it, with its heading.
        dialog.filterPages("whitespace");
        QCOMPARE(visibleRows(list), QStringList({"Editor", "Editor View"}));
        QCOMPARE(stack->currentWidget(), editor);
        dialog.filterPages("conflicts");
        QCOMPARE(visibleRows(list), QStringList({"Keymap"}));
        dialog.filterPages("behavior");
        QCOMPARE(visibleRows(list), QStringList({"Appearance & Behavior", "General", "Appearance"}));
        dialog.filterPages("");
        QCOMPARE(visibleRows(list).size(), 6);

        dialog.showPage("Appearance");
        QCOMPARE(stack->currentWidget(), appearance);
        dialog.showPage("Appearance & Behavior");
        QCOMPARE(stack->currentWidget(), appearance);
    }

    void keymapRowsShareNoShortcutWithoutAsking() {
        QCOMPARE(je::keymap::conflictingRows({"Ctrl+A", "Ctrl+B, Ctrl+A", "", "Ctrl+A"}, 0, "Ctrl+A"), QList<int>({1, 3}));
        QVERIFY(je::keymap::conflictingRows({"Ctrl+A"}, 1, QString()).isEmpty());
        QCOMPARE(je::keymap::withoutShortcut("Ctrl+B, Ctrl+A, F2", "Ctrl+A"), QString("Ctrl+B, F2"));

        QAction first("First");
        QAction second("Second");
        QAction third("Third");
        const QKeySequence key(Qt::CTRL | Qt::Key_K);
        second.setShortcut(key);
        third.setShortcut(key);
        je::KeymapSettingsPage page({&first, &second, &third});
        auto* tree = page.findChild<QTreeWidget*>();
        QVERIFY(tree);
        QStringList asked;
        auto choice = je::KeymapSettingsPage::ConflictChoice::Cancel;
        page.setConflictPrompt([&](const QString&, const QStringList& actions) {
            asked = actions;
            return choice;
        });
        tree->setCurrentItem(tree->topLevelItem(0));
        const QString text = key.toString(QKeySequence::NativeText);

        // 取消：什麼都不變 / Cancel: nothing changes.
        page.assignShortcut(key);
        QCOMPARE(asked, QStringList({"Second", "Third"}));
        QCOMPARE(tree->topLevelItem(0)->text(1), QString());
        QCOMPARE(tree->topLevelItem(1)->text(1), text);

        // 移除：只有新指定的動作保留這組鍵 / Remove: only the newly assigned action keeps the keys.
        choice = je::KeymapSettingsPage::ConflictChoice::Remove;
        page.assignShortcut(key);
        QCOMPARE(tree->topLevelItem(0)->text(1), text);
        QCOMPARE(tree->topLevelItem(1)->text(1), QString());
        QCOMPARE(tree->topLevelItem(2)->text(1), QString());

        // 沒有衝突時不詢問 / No question without a conflict.
        asked.clear();
        tree->setCurrentItem(tree->topLevelItem(1));
        page.assignShortcut(QKeySequence(Qt::CTRL | Qt::Key_J));
        QVERIFY(asked.isEmpty());
    }
};

QTEST_MAIN(TestSettingsDialog)
#include "test_settings_dialog.moc"
