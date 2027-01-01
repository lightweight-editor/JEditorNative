#pragma once

#include <QString>

namespace je {

// 只能找出常見格式，分享前仍須逐項核對。
// Only common patterns can be detected. Review every item before sharing.
bool workflowSensitive(const QString& text);

}  // namespace je
