// 設定對話框的清單：分類標題、依頁內選項文字搜尋，以及切換頁面
// The settings dialog's list: category headings, searching by the option texts inside pages, and switching pages.

#include "ui/SettingsDialog.h"

#include <QCheckBox>
#include <QLabel>
#include <QListWidget>
#include <QStackedWidget>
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
};

QTEST_MAIN(TestSettingsDialog)
#include "test_settings_dialog.moc"
