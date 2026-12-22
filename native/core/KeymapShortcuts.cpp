#include "core/KeymapShortcuts.h"

namespace je::keymap {

namespace {

const QString& separator() {
    static const QString text = QStringLiteral(", ");
    return text;
}

}  // namespace

QStringList shortcutParts(const QString& row) {
    return row.split(separator(), Qt::SkipEmptyParts);
}

QList<int> conflictingRows(const QStringList& rows, int self, const QString& shortcut) {
    QList<int> found;
    if (shortcut.isEmpty()) {
        return found;
    }
    for (int row = 0; row < rows.size(); ++row) {
        if (row != self && shortcutParts(rows.at(row)).contains(shortcut)) {
            found.append(row);
        }
    }
    return found;
}

QString withoutShortcut(const QString& row, const QString& shortcut) {
    QStringList parts = shortcutParts(row);
    parts.removeAll(shortcut);
    return parts.join(separator());
}

}  // namespace je::keymap
