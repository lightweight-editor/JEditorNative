#pragma once

#include "core/RunConfig.h"

#include <QByteArray>

#include <functional>

namespace je {

/// 執行一次就結束的用戶端程式（ssh、docker、sftp、curl），在工作執行緒上等它做完。
/// A client program that runs once and ends (ssh, docker, sftp, curl). The caller, a worker thread, waits for it.
struct ClientReply {
    enum class End { Exited, Failed, Stopped, TooLarge };
    /// Failed：無法啟動或當掉；Stopped：逾時或被取消 / Failed: could not start, or crashed. Stopped: timed out or canceled.
    End end = End::Failed;
    int code = -1;
    QByteArray output;
    /// 標準錯誤的最後一段 / The last part of standard error.
    QByteArray errors;
};

struct ClientLimits {
    qsizetype outputBytes = 0;
    int timeoutMs = 0;
};

ClientReply runClient(const RunCommand& command, const QByteArray& input, const ClientLimits& limits,
                      const std::function<bool()>& canceled);

}  // namespace je
