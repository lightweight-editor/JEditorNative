#include "ui/AppearanceMenu.h"

#include "ui/MainMenuBar.h"
#include "ui/Theme.h"

#include <QActionGroup>
#include <QFileDialog>
#include <QMenu>
#include <QMessageBox>

namespace je {

namespace {

// 單選清單：目前的項目打勾 / A radio list with the current entry checked.
QAction* addRadio(QMenu* menu, QActionGroup* group, const QString& text, bool checked) {
    QAction* action = menu->addAction(text);
    action->setCheckable(true);
    action->setChecked(checked);
    group->addAction(action);
    return action;
}

// 清空選單，連同上次建立的動作群組，避免每次打開都留下一個 / Empty the menu, including the last action group, so none pile up.
QActionGroup* resetMenu(QMenu* menu) {
    menu->clear();
    qDeleteAll(menu->findChildren<QActionGroup*>(QString(), Qt::FindDirectChildrenOnly));
    return new QActionGroup(menu);
}

void fillThemes(QMenu* menu) {
    QActionGroup* group = resetMenu(menu);
    ThemeManager& manager = ThemeManager::instance();
    for (const UiThemeInfo& theme : manager.uiThemes()) {
        QAction* action = addRadio(menu, group, theme.name, theme.id == manager.uiThemeId());
        const QString id = theme.id;
        QObject::connect(action, &QAction::triggered, menu, [id] { ThemeManager::instance().setUiTheme(id); });
    }
}

void importScheme(QWidget* parent) {
    const QString path = QFileDialog::getOpenFileName(parent, QObject::tr("Import Color Scheme"), QString(),
                                                      QObject::tr("Color schemes (*.icls *.json)"));
    if (path.isEmpty()) {
        return;
    }
    ThemeManager::instance().importColorScheme(path, parent, [parent](const QString& id, const QString& error) {
        if (id.isEmpty()) {
            QMessageBox::warning(parent, QObject::tr("Import Color Scheme"), QObject::tr("Could not import: %1").arg(error));
            return;
        }
        ThemeManager::instance().setColorScheme(id);
    });
}

void fillSchemes(QMenu* menu, QWidget* parent) {
    QActionGroup* group = resetMenu(menu);
    ThemeManager& manager = ThemeManager::instance();
    QAction* match = addRadio(menu, group, QObject::tr("Match Theme"), manager.colorSchemeId().isEmpty());
    QObject::connect(match, &QAction::triggered, menu, [] { ThemeManager::instance().setColorScheme(QString()); });
    menu->addSeparator();
    for (const ColorScheme& scheme : manager.colorSchemes()) {
        QAction* action = addRadio(menu, group, scheme.name, scheme.id == manager.colorSchemeId());
        const QString id = scheme.id;
        QObject::connect(action, &QAction::triggered, menu, [id] { ThemeManager::instance().setColorScheme(id); });
    }
    menu->addSeparator();
    menu->addAction(QObject::tr("Import Color Scheme (.icls, .json)…"), parent, [parent] { importScheme(parent); });
}

void fillStyles(QMenu* menu) {
    QActionGroup* group = resetMenu(menu);
    ThemeManager& manager = ThemeManager::instance();
    for (const WidgetStyleInfo& style : manager.widgetStyles()) {
        QAction* action = addRadio(menu, group, style.name, style.id == manager.widgetStyleId());
        const QString id = style.id;
        QObject::connect(action, &QAction::triggered, menu, [id] { ThemeManager::instance().setWidgetStyle(id); });
    }
}

}  // namespace

void addAppearanceMenu(QMenu* view, QWidget* parent) {
    QMenu* appearance = view->addMenu(QObject::tr("Appearance"));
    QMenu* themes = appearance->addMenu(QObject::tr("Theme"));
    QMenu* schemes = appearance->addMenu(QObject::tr("Editor Color Scheme"));
    QMenu* styles = appearance->addMenu(QObject::tr("Widget Style"));
    QObject::connect(themes, &QMenu::aboutToShow, themes, [themes] { fillThemes(themes); });
    QObject::connect(schemes, &QMenu::aboutToShow, schemes, [schemes, parent] { fillSchemes(schemes, parent); });
    QObject::connect(styles, &QMenu::aboutToShow, styles, [styles] { fillStyles(styles); });
    QAction* menuRow = appearance->addAction(QObject::tr("Main Menu in a Separate Row"));
    menuRow->setCheckable(true);
    QObject::connect(appearance, &QMenu::aboutToShow, menuRow, [menuRow] { menuRow->setChecked(MainMenuBar::usesSeparateRow()); });
    QObject::connect(menuRow, &QAction::triggered, menuRow, [](bool on) { MainMenuBar::setSeparateRow(on); });
    appearance->addSeparator();
    // 照 PyCharm 的 Increase/Decrease Font Size in All Editors：Alt+Shift+. 放大、Alt+Shift+, 縮小。
    // Ctrl+Shift+. 是 Fold Code Block、Ctrl+0 是書籤 0，所以重設大小和 PyCharm 一樣沒有預設快捷鍵。
    // As PyCharm's Increase/Decrease Font Size in All Editors: Alt+Shift+. enlarges and Alt+Shift+,
    // shrinks. Ctrl+Shift+. is Fold Code Block and Ctrl+0 bookmark 0, so Reset, as in PyCharm, has no
    // default shortcut.
    QAction* zoomIn = appearance->addAction(QObject::tr("Zoom In"), parent, [] { ThemeManager::instance().zoomIn(); });
    zoomIn->setShortcuts({QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Period), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Greater)});
    QAction* zoomOut = appearance->addAction(QObject::tr("Zoom Out"), parent, [] { ThemeManager::instance().zoomOut(); });
    zoomOut->setShortcuts({QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Comma), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Less)});
    appearance->addAction(QObject::tr("Reset Zoom"), parent, [] { ThemeManager::instance().resetZoom(); });
}

}  // namespace je
