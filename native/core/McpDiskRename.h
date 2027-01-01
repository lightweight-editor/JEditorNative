#pragma once

#include "core/McpCodeTools.h"

namespace je {

/// 在檢查點佇列的工作執行緒呼叫，避免同一工作階段的重新命名互相穿插。
/// Run on the checkpoint worker to keep renames from this session in order.
QJsonObject applyMcpDiskRename(const McpCodeTools::Rename& rename, const McpCodeTools::Resolve& resolve,
                               const std::function<bool()>& mayWrite);

}  // namespace je
