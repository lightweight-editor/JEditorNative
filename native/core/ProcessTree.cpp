#include "core/ProcessTree.h"

#include <QProcess>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <cerrno>
#include <csignal>
#include <sys/types.h>
#endif

namespace je {

namespace {

#ifdef Q_OS_WIN
constexpr UINT kKilledExitCode = 1;
#endif

}  // namespace

bool processRuns(qint64 pid) {
    if (pid <= 0) {
        return false;
    }
#ifdef Q_OS_WIN
    HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    const bool running = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
    CloseHandle(handle);
    return running;
#else
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#endif
}

ProcessTree::~ProcessTree() {
#ifdef Q_OS_WIN
    // 不設 KILL_ON_JOB_CLOSE：程式自己結束後留下的程序照舊，只有按「停止」才結束整棵樹
    // No KILL_ON_JOB_CLOSE: what a program leaves behind when it ends by itself stays; only Stop ends the tree.
    if (job_ != nullptr) {
        CloseHandle(job_);
    }
#endif
}

void ProcessTree::prepare(QProcess& process) {
#ifdef Q_OS_WIN
    Q_UNUSED(process);
#else
    process.setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
#endif
}

void ProcessTree::attach(const QProcess& process) {
#ifdef Q_OS_WIN
    const qint64 pid = process.processId();
    if (pid <= 0 || job_ != nullptr) {
        return;
    }
    HANDLE handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return;
    }
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    // 程序已在別的不允許巢狀的 Job 裡時指派會失敗，那就退回只結束父程序
    // Assignment fails when the process already sits in a job that forbids nesting; Stop then ends only the parent.
    if (job != nullptr && AssignProcessToJobObject(job, handle) == 0) {
        CloseHandle(job);
        job = nullptr;
    }
    CloseHandle(handle);
    job_ = job;
#else
    Q_UNUSED(process);
#endif
}

void ProcessTree::kill(QProcess& process) {
#ifdef Q_OS_WIN
    if (job_ != nullptr) {
        TerminateJobObject(job_, kKilledExitCode);
    }
#else
    // 子程序是 session 首領，所以它的 pid 就是程序群組 / The child leads its session, so its pid is the process group.
    const qint64 pid = process.processId();
    if (pid > 0) {
        ::kill(-static_cast<pid_t>(pid), SIGKILL);
    }
#endif
    process.kill();
}

}  // namespace je
