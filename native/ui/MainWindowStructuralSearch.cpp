#include "ui/MainWindow.h"

#include "ui/StructuralSearchDialog.h"

#include <QMenu>

namespace je {

// PyCharm 的 Edit › Find › Search Structurally… 與 Replace Structurally… 預設沒有快捷鍵
// PyCharm's Edit › Find › Search Structurally… and Replace Structurally… have no default shortcut.
void MainWindow::addStructuralSearchActions(QMenu* edit) {
    const auto show = [this](bool replace) {
        StructuralSearchHooks hooks;
        hooks.currentEditor = [this] { return currentEditor(); };
        hooks.editors = [this] { return editors(); };
        hooks.editorForPath = [this](const QString& path) { return editorForPath(path); };
        hooks.written = [this](const QString& path, const QList<SavedText>& saves) { recordOwnChanges(path, saves); };
        hooks.openLocation = [this](const QString& path, int line, int column) { openLocation(path, {line, column}); };
        StructuralSearchDialog::showFor(this, fileIndex_, hooks, replace);
    };
    addAction(edit, tr("Search Structurally…"), QKeySequence(), [show] { show(false); });
    addAction(edit, tr("Replace Structurally…"), QKeySequence(), [show] { show(true); });
}

}  // namespace je
