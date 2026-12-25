#pragma once

#include <QtGlobal>

class QProcess;

namespace je {

/// 讓「停止」連同子程序一起結束：開發伺服器的 reloader（Django、uvicorn、Flask）會另開子程序，只結束父程序會讓
/// 子程序繼續佔著連接埠。Windows 用 Job Object，其他平台讓子程序成為新 session 的首領，再對整個程序群組送訊號。
/// Make Stop end the child processes too: development servers' reloaders (Django, uvicorn, Flask) start a child,
/// and ending only the parent leaves the child holding the port. Windows uses a Job Object; elsewhere the child leads
/// a new session and the whole process group gets the signal.
class ProcessTree final {
public:
    ProcessTree() = default;
    ~ProcessTree();
    ProcessTree(const ProcessTree&) = delete;
    ProcessTree& operator=(const ProcessTree&) = delete;

    /// 啟動前呼叫：非 Windows 平台讓子程序開新的 session / Call before start: elsewhere than Windows the child opens a
    /// new session.
    static void prepare(QProcess& process);
    /// started 之後呼叫：Windows 把程序放進 Job Object / Call after started: on Windows put the process in a Job Object.
    void attach(const QProcess& process);
    /// 結束程序與它啟動的所有子程序；程序自己已經結束時，留下來的也算 / End the process and every process it started, also those that outlived it.
    void kill(QProcess& process);

private:
    void* job_ = nullptr;
    qint64 pid_ = 0;
};

/// 這個 pid 的程序還在執行（可能是別的使用者的）/ A process with this pid is running, possibly another user's.
bool processRuns(qint64 pid);

}  // namespace je
