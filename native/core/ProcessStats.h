#pragma once

#include <QString>

namespace je {

/// 本行程目前佔用的實體記憶體（位元組），無法取得時回傳 -1。
/// The physical memory this process uses right now, in bytes; -1 when it cannot be read.
qint64 currentMemoryUsage();

/// 以 MB 顯示的記憶體量 / A memory amount shown in megabytes.
QString formatMegabytes(qint64 bytes);

}  // namespace je
