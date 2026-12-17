#pragma once

#include <QCoreApplication>
#include <QProcess>

namespace je {

/// 關閉分頁或重跑時，舊程序仍可能輸出。先解除回呼，將最後的清理交給事件迴圈。
/// A stopped process can still send output. Detach the old owner and let the event loop reap it.
inline void retireProcess(QProcess* process, QObject* owner) {
    if (!process) {
        return;
    }
    process->disconnect(owner);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    process->setParent(QCoreApplication::instance());
    QObject::connect(process, &QProcess::finished, process, &QObject::deleteLater);
    QObject::connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
        }
    });
    if (process->state() == QProcess::Starting) {
        QObject::connect(process, &QProcess::started, process, &QProcess::kill);
    }
    process->kill();
}

}  // namespace je
