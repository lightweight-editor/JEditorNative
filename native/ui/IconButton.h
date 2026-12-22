#pragma once

#include "ui/Icons.h"
#include "ui/UiMetrics.h"

#include <QToolButton>

namespace je {

/// 改成只顯示圖示的平面按鈕。文字留在 text()，提示與無障礙名稱由它而來，所以圖示看不懂時滑過去就有答案，
/// 螢幕閱讀器與測試也照樣找得到它。
/// Turn a button into a flat one that shows only its icon. The words stay in text() and feed the tooltip and the
/// accessible name, so hovering explains an unfamiliar icon, and screen readers and tests still find it.
inline QToolButton* showIconOnly(QToolButton* button, IconId id, IconTone tone = IconTone::Normal) {
    constexpr int kIconSize = 16;
    button->setIcon(icon(id, tone));
    button->setIconSize(QSize(scaled(kIconSize), scaled(kIconSize)));
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setAutoRaise(true);
    // Tab 能走到，但點一下不會搶走編輯器的焦點 / Reachable with Tab, but a click does not take the editor's focus.
    button->setFocusPolicy(Qt::TabFocus);
    if (button->accessibleName().isEmpty()) {
        button->setAccessibleName(button->text());
    }
    if (button->toolTip().isEmpty() || button->toolTip() == button->text()) {
        button->setToolTip(button->accessibleName());
    }
    return button;
}

}  // namespace je
