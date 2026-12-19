#pragma once

#include "core/Settings.h"
#include "ui/SettingsPage.h"
#include "ui/TerminalPanel.h"

#include <QAction>

#include <QDialog>
#include <QList>

class QAction;
class QCheckBox;
class QComboBox;
class QKeySequenceEdit;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

/// PyCharm 的 Settings（Ctrl+Alt+S）：左邊頁面清單，右邊內容；各功能提供自己的 SettingsPage。
/// PyCharm's Settings (Ctrl+Alt+S): the list of pages on the left, the page on the right; each
/// feature supplies its own SettingsPage.
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget* parent = nullptr);

    /// category 非空白時，頁面放在該分類標題底下（照 PyCharm 的 Appearance & Behavior、Editor…）；空白則是獨立的頁面。
    /// A non-empty category puts the page under that heading (as PyCharm's Appearance & Behavior, Editor…); an empty
    /// one makes it a page of its own.
    void addPage(SettingsPage* page, const QString& category = QString());
    void showPage(const QString& title);
    /// 依頁名、分類與頁面裡的選項文字篩選左邊清單 / Filters the list by page title, category and the option texts
    /// inside each page.
    void filterPages(const QString& query);

signals:
    /// 套用之後發出，讓視窗把新設定用上 / Emitted after Apply, so the window can put new settings to use.
    void applied();

private:
    QWidget* createNavigation();
    void applyAll();
    void showRow(int row);
    static QString pageText(const QWidget* page);

    QListWidget* list_;
    QStackedWidget* stack_;
    QList<SettingsPage*> pages_;
    QString lastCategory_;
};

/// 一般：介面語言、開專案的方式、分頁上限、貼上時縮排 / General: interface language, how projects open,
/// the tab limit and indent on paste.
class GeneralSettingsPage : public SettingsPage {
public:
    explicit GeneralSettingsPage(QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    QComboBox* language_;
    QComboBox* openMode_;
    QSpinBox* tabLimit_;
    QCheckBox* indentOnPaste_;
    QCheckBox* autoSaveOnDeactivate_;
    QSpinBox* autoSaveIdle_;
    QString initialLanguage_;
};

/// 執行與終端機 / Run and terminal.
class RunSettingsPage : public SettingsPage {
public:
    explicit RunSettingsPage(QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    void addDetectedShells(const QList<ShellChoice>& shells);

    QCheckBox* showPlots_;
    QCheckBox* showValuesInline_;
    /// 可編輯：列出偵測到的殼層，也能打任何指令 / Editable: lists the detected shells and takes any command.
    QComboBox* shell_;
};

/// 鍵盤配置：列出所有選單動作，可改快捷鍵或還原預設；寫入 keymap/<動作名稱>。
/// Keymap: every menu action, with its shortcut editable or reset; written to keymap/<action name>.
class KeymapSettingsPage : public SettingsPage {
public:
    KeymapSettingsPage(const QList<QAction*>& actions, QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    void onSelected();
    void setShortcut(const QKeySequence& shortcut, bool reset);

    QList<QAction*> actions_;
    QLineEdit* filter_;
    QTreeWidget* tree_;
    QKeySequenceEdit* editor_;
};

/// 設定值：介面語言（空白表示跟隨系統）/ The interface language setting (empty follows the system).
inline constexpr char kInterfaceLanguageKey[] = "ui/language";
inline constexpr char kTabLimitKey[] = "editor/tabLimit";
inline constexpr char kIndentOnPasteKey[] = "editor/indentOnPaste";
inline constexpr char kShowPlotsKey[] = "run/showPlots";
inline constexpr int kDefaultTabLimit = 10;
/// 動作的預設快捷鍵存在這個屬性裡，鍵盤配置頁用來還原 / Actions keep their default shortcuts in this property.
inline constexpr char kDefaultShortcutsProperty[] = "jeDefaultShortcuts";
/// 外掛指令的鍵盤配置名稱（plugin.<外掛>.<指令>）放在這個屬性；其他動作用選單文字推出名稱。
/// Plugin commands keep their keymap name (plugin.<plugin>.<command>) in this property; other actions
/// derive it from their menu text.
inline constexpr char kKeymapNameProperty[] = "jeKeymapName";
inline QString actionKeymapName(const QAction* action) {
    const QVariant name = action->property(kKeymapNameProperty);
    return name.isValid() ? name.toString() : actionSettingsName(action->text());
}

}  // namespace je
