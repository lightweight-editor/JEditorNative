#pragma once

#include "core/ConsoleProcess.h"

namespace je {

/// 停點所屬的實際執行步驟。沒有可靠的 pytest 事件時 number 為 0。
/// The observed step at a stop. Without a reliable pytest event, number is zero.
struct PytestDebugStep {
    int number = 0;
    int total = 0;
    int occurrence = 0;
    int hits = 0;
    bool target = false;
    bool reordered = false;
    QString node;
    int failureNumber = 0;
    QString failurePath;
    int failureLine = -1;
};

inline constexpr char kPytestDebugScript[] = "debug_pytest.py";

QFuture<ConsoleDirectory> preparePytestDebug(const QStringList& cases);
PytestDebugStep readPytestDebugStep(const ConsoleDirectory& directory, const QStringList& cases,
                                   int targetCase, const QString& root);

}  // namespace je
