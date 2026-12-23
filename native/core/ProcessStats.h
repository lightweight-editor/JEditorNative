#pragma once

#include <QString>

namespace je {

/// 本行程目前佔用的實體記憶體（位元組），無法取得時回傳 -1。
/// The physical memory this process uses right now, in bytes; -1 when it cannot be read.
qint64 currentMemoryUsage();

/// 量記憶體門檻用的數字：Windows 是私有記憶體（不含共用的 DLL，也不受系統修剪工作集影響），其他系統同 currentMemoryUsage。
/// The figure for memory budgets: private memory on Windows (no shared DLLs, unaffected when the system trims the working
/// set), the same as currentMemoryUsage elsewhere.
qint64 budgetedMemoryUsage();

struct MemorySample {
    qint64 editor = -1;
    qint64 childBytes = 0;
    int children = 0;
    bool includesChildren = false;
    bool incomplete = false;

    qint64 total() const { return editor < 0 ? -1 : editor + childBytes; }
};

MemorySample sampleMemory();

/// 以 MB 顯示的記憶體量 / A memory amount shown in megabytes.
QString formatMegabytes(qint64 bytes);

}  // namespace je
