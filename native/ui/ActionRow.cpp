#include "ui/ActionRow.h"

#include "ui/FlatPainter.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QPainter>

namespace je {

namespace {

// 以 16 像素行高設計的尺寸 / Sizes designed at a 16-pixel line height.
constexpr int kHeight = 36;
constexpr int kTallHeight = 50;
constexpr int kPadding = 10;
constexpr int kIconSize = 18;
constexpr int kRadius = 6;
constexpr int kMinimumWidth = 200;
constexpr int kPressedAlpha = 40;

QColor translucent(QColor color, int alpha) {
    color.setAlpha(alpha);
    return color;
}

}  // namespace

ActionRow::ActionRow(IconId icon, const QString& title, QWidget* parent, Look look)
    : QPushButton(title, parent), icon_(icon), look_(look) {
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void ActionRow::setDescription(const QString& description) {
    description_ = description;
    setAccessibleDescription(description);
    updateGeometry();
    update();
}

void ActionRow::setShortcutText(const QString& keys) {
    keys_ = keys;
    updateGeometry();
    update();
}

QSize ActionRow::sizeHint() const {
    const QFontMetrics metrics(font());
    const int words = std::max(metrics.horizontalAdvance(text()), metrics.horizontalAdvance(description_));
    const int keys = keys_.isEmpty() ? 0 : metrics.horizontalAdvance(keys_) + 2 * scaled(kPadding);
    return {3 * scaled(kPadding) + scaled(kIconSize) + words + keys, scaled(description_.isEmpty() ? kHeight : kTallHeight)};
}

QSize ActionRow::minimumSizeHint() const {
    return {std::min(sizeHint().width(), scaled(kMinimumWidth)), sizeHint().height()};
}

void ActionRow::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    const Theme& theme = currentTheme();
    const bool primary = look_ == Look::Primary && isEnabled();
    const QColor ink = !isEnabled() ? theme.mutedForeground : primary ? theme.accentText : theme.foreground;
    const QColor edge = hasFocus() ? (primary ? theme.foreground : theme.link) : QColor(Qt::transparent);
    const QColor lit = underMouse() && isEnabled() ? theme.hover : QColor(Qt::transparent);
    flat::roundedRect(&painter, rect(), primary ? theme.accent : lit, edge, scaled(kRadius));
    if (isDown() || (primary && underMouse())) {
        flat::roundedRect(&painter, rect(), translucent(ink, isDown() ? kPressedAlpha : kPressedAlpha / 2), Qt::transparent, scaled(kRadius));
    }
    const int side = scaled(kIconSize);
    const int padding = scaled(kPadding);
    paintIcon(&painter, icon_, QRectF(padding, (height() - side) / 2.0, side, side), primary ? ink : theme.link);
    QRect area = rect().adjusted(2 * padding + side, 0, -padding, 0);
    if (!keys_.isEmpty()) {
        painter.setPen(primary ? ink : theme.mutedForeground);
        painter.drawText(area, Qt::AlignRight | Qt::AlignVCenter, keys_);
        area.setRight(area.right() - fontMetrics().horizontalAdvance(keys_) - padding);
    }
    const int line = fontMetrics().height();
    if (!description_.isEmpty()) {
        const int top = (height() - 2 * line) / 2;
        painter.setPen(theme.mutedForeground);
        painter.drawText(QRect(area.left(), top + line, area.width(), line), Qt::AlignLeft | Qt::AlignVCenter,
                         fontMetrics().elidedText(description_, Qt::ElideRight, area.width()));
        area = QRect(area.left(), top, area.width(), line);
    }
    painter.setPen(ink);
    painter.drawText(area, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextShowMnemonic,
                     fontMetrics().elidedText(text(), Qt::ElideRight, area.width(), Qt::TextShowMnemonic));
}

}  // namespace je
