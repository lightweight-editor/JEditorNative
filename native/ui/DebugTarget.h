#pragma once

#include "core/DapClient.h"
#include "ui/DebugSession.h"

#include <QJsonObject>
#include <QObject>

namespace je {

/// 偵錯中的一個程序：和轉接器的連線，以及它停在哪裡。物件本身也是請求的 context，程序結束後遲到的回答不會送達。
/// One debugged process: its adapter connection and where it stopped. It is also the context of its requests, so a late
/// answer never arrives once the process is gone.
struct DebugTarget final : QObject {
    DebugTarget(qint64 id, QObject* parent) : QObject(parent), client(new DapClient(this)), process(id) {}

    void reset() {
        threads.clear();
        thread = 0;
        initialized = stopped = atBreakpoint = byPause = false;
    }

    DapClient* const client;
    const qint64 process;
    QList<DebugThread> threads;
    /// 停下來的執行緒 / The thread that stopped.
    int thread = 0;
    bool initialized = false;
    bool stopped = false;
    bool atBreakpoint = false;
    bool byPause = false;
    QString stopReason;
};

QProcessEnvironment adapterEnvironment(const DebugLaunch& launch);
QJsonObject initializeArguments(bool javaScript);

}  // namespace je
