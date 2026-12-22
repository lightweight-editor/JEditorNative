#include "ui/EmptyEditor.h"

#include "ui/ActionRow.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QEvent>
#include <QLabel>
#include <QTabWidget>
#include <QVBoxLayout>

namespace je {

namespace {

// 以 16 像素行高設計的尺寸，經 scaled() 跟著字型縮放 / Sizes designed at a 16-pixel line height, scaled with the font.
constexpr int kColumnWidth = 340;
constexpr int kRowSpacing = 2;

}  // namespace

EmptyEditor::EmptyEditor(QTabWidget* tabs, const QList<Entry>& entries) : QWidget(tabs) {
    setObjectName(QStringLiteral("WorkspaceShortcuts"));
    auto* outer = new QVBoxLayout(this);
    outer->addStretch(2);
    auto* column = new QWidget(this);
    column->setFixedWidth(scaled(kColumnWidth));
    auto* rows = new QVBoxLayout(column);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(scaled(kRowSpacing));
    for (const auto& [id, action] : entries) {
        auto* row = new ActionRow(id, {}, column);
        const auto refresh = [row, action = action] {
            row->setText(action->text().section(u'\t', 0, 0));
            row->setShortcutText(action->shortcut().isEmpty() ? action->text().section(u'\t', 1)
                                                              : action->shortcut().toString(QKeySequence::NativeText));
            row->setEnabled(action->isEnabled());
        };
        refresh();
        connect(action, &QAction::changed, row, refresh);
        connect(row, &QPushButton::clicked, action, &QAction::trigger);
        rows->addWidget(row);
    }
    outer->addWidget(column, 0, Qt::AlignHCenter);
    auto* hint = new QLabel(tr("Drop files here to open them"), this);
    hint->setForegroundRole(QPalette::PlaceholderText);
    outer->addSpacing(uiUnit());
    outer->addWidget(hint, 0, Qt::AlignHCenter);
    outer->addStretch(3);
    tabs->installEventFilter(this);
    connect(tabs, &QTabWidget::currentChanged, this, [this](int index) { setVisible(index < 0); });
}

bool EmptyEditor::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize) {
        setGeometry(parentWidget()->rect());
    }
    return false;
}

}  // namespace je
