#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace je {

/// 程式當掉時在 folder 寫下報告：Windows 是 .dmp（minidump）加 .txt 摘要，其他系統是 .txt 的呼叫堆疊。只存在這台電腦，
/// 不傳送任何東西。平常只登記處理函式，不佔記憶體也不建立資料夾。整個程式呼叫一次。
/// Write a report into folder when the program crashes: a .dmp (minidump) with a .txt summary on Windows, a .txt with the
/// call stack elsewhere. It stays on this computer and nothing is sent. Until then only the handlers are registered; no
/// memory is used and no folder is made. Call once per process.
void installCrashReporter(const QString& folder, const QByteArray& version);

/// 報告的 .txt，新的在前 / The .txt of each report, newest first.
QStringList crashReports(const QString& folder);

/// 只留最新的 keep 份報告（連同 .dmp）/ Keep only the newest keep reports, with their .dmp files.
void pruneCrashReports(const QString& folder, int keep);

}  // namespace je
