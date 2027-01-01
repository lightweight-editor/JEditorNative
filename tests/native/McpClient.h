#pragma once

#include "McpStdio.h"

#include <QAction>

namespace mcp_fixture {

/// 選一個存取權限，像使用者在選單裡選的一樣 / Choose an access level, as the user does in the menu.
inline void allow(const QObject& window, const QString& level) {
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->text() == level) {
            action->trigger();
            return;
        }
    }
    QFAIL("no such access level");
}

}  // namespace mcp_fixture
