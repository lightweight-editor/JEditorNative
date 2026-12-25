#pragma once

#include "core/CodeInspection.h"

#include <QString>

namespace je {

/// 交給代理的問題清單，一行一個：「src/a.py:12:4 error: 訊息 [來源 規則]」；檔案與行依序排列，超過 limit 的只寫數量
/// The problems for an agent, one per line: "src/a.py:12:4 error: message [source rule]", sorted by file and line. Beyond limit only
/// their number is given.
QString problemsText(const ProblemsByFile& problems, const QString& root, int limit);

}  // namespace je
