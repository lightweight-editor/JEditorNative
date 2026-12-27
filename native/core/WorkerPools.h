#pragma once

#include <QThread>

class QThreadPool;

namespace je {

/// 只有能自行略過過時工作的佇列才選 Finish / Use Finish only when queued tasks can discard stale work themselves.
enum class PendingWork { Discard, Finish };

/// 建立一個不會被解構的工作執行緒池。QApplication 結束時預設清掉排隊中的工作，並最多等兩秒讓工作收尾；
/// 之後的執行緒由作業系統在行程結束時回收。
/// 不能用一般的 static（行程結束時 Windows 已終止執行緒，解構會永遠等下去），也不能隨 QApplication 解構
/// （仍在執行、正等待程序或事件的工作會讓解構卡住）。
/// Creates a worker pool that is never destroyed. When QApplication ends, queued work is dropped by default and remaining
/// work gets at most two seconds to finish; the threads are reclaimed by the system when the process exits.
/// A plain static cannot be used (by process exit Windows has ended the threads and the destructor waits
/// forever), and neither can destruction with QApplication (work still waiting on a process or an event makes
/// the destructor hang).
QThreadPool* createWorkerPool(int maxThreads, QThread::Priority priority = QThread::InheritPriority, PendingWork pending = PendingWork::Discard);

}  // namespace je
