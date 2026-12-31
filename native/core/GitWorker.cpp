#include "core/GitWorker.h"

#include "core/LspTypes.h"
#include "core/ProcessTree.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScopeGuard>

namespace je {

namespace {

// 輪詢間隔決定取消多快生效；讀取逾時避免卡住的 git（例如網路磁碟）永遠佔住讀取通道。
// The poll interval bounds how fast cancellation lands; the read timeout keeps a stuck git (a network
// drive, say) from holding the read lane forever.
constexpr int kPollMs = 100;
constexpr qint64 kReadTimeoutMs = 90000;

}  // namespace

std::shared_ptr<QReadWriteLock> gitFolderAccess(const QString& folder) {
    using Locks = QHash<QString, std::weak_ptr<QReadWriteLock>>;
    static QMutex mutex;
    static Locks locks;
    const auto key = pathKey(folder);
    const QMutexLocker guard(&mutex);
    if (const auto access = locks.value(key).lock()) {
        return access;
    }
    locks.removeIf([](Locks::iterator it) { return it.value().expired(); });
    auto access = std::make_shared<QReadWriteLock>();
    locks.insert(key, access);
    return access;
}

GitOutput runGitWorker(const GitContext& context, const QStringList& arguments, const QByteArray& input, int maxBytes) {
    if (context.cancelled && context.cancelled->load()) {
        return {};
    }
    // Windows 不能移除子程序的工作目錄。清理已排隊時，不再讓新程序進去。
    // Windows keeps a child's working directory open. Stop starting new processes once removal is queued.
    const auto access = gitFolderAccess(context.root);
    if (!access->tryLockForRead()) {
        return {false, {}, QCoreApplication::translate("GitWorker", "it changed in the meantime")};
    }
    const auto release = qScopeGuard([&access] { access->unlock(); });
    ProcessTree tree;
    QProcess process;
    process.setWorkingDirectory(context.root);
    // 在 Linux 與 macOS 上，啟動程式會改寫這份環境裡的快取而不上鎖；同一個 context 會同時用在幾條執行緒上，所以每次用自己的一份
    // On Linux and macOS, starting a program writes to a cache inside the environment without a lock. One context is used by several
    // threads at once, so every start gets a copy of its own.
    QProcessEnvironment environment;
    environment.insert(context.environment);
    process.setProcessEnvironment(environment);
    // Git 啟動器可能另開程序讀寫暫存索引，取消時要一起停止 / Git launchers can delegate access to the temporary index.
    ProcessTree::prepare(process);
    QObject::connect(&process, &QProcess::started, &process, [&tree, &process] { tree.attach(process); });
    process.start(context.executable, arguments);
    if (!input.isEmpty()) {
        process.write(input);
    }
    process.closeWriteChannel();
    QElapsedTimer timer;
    timer.start();
    const bool readOnly = context.environment.value("GIT_OPTIONAL_LOCKS") == QStringLiteral("0");
    QByteArray output;
    QByteArray error;
    do {
        process.waitForFinished(kPollMs);
        output += process.readAllStandardOutput();
        error += process.readAllStandardError();
        const bool cancelled = readOnly && ((context.cancelled && context.cancelled->load()) || timer.hasExpired(kReadTimeoutMs));
        if (cancelled || output.size() + error.size() > maxBytes) {
            tree.kill(process);
            process.waitForFinished();
            return {false, {}, cancelled ? QCoreApplication::translate("GitWorker", "Git read cancelled or timed out.")
                                         : QCoreApplication::translate("GitWorker", "Git output is too large to process safely.")};
        }
    } while (process.state() != QProcess::NotRunning);
    if (process.error() == QProcess::FailedToStart || process.exitStatus() != QProcess::NormalExit) {
        return {false, {}, process.errorString()};
    }
    const bool ok = process.exitCode() == 0;
    if (!ok && error.isEmpty()) {
        error = output;
    }
    return {ok, output, QString::fromUtf8(error).trimmed(), true};
}

GitSnapshot readGitSnapshot(const GitContext& context) {
    // submodule 只看換了提交沒有：裡面沒提交的修改在這個倉庫裡不能提交
    // A submodule counts only once its commit changed: edits inside it cannot be committed from this repository.
    const auto result = runGitWorker(context, {"status", "--porcelain=v2", "--branch", "--untracked-files=all",
                                               "--ignore-submodules=dirty", "-z"});
    if (!result.ok) {
        return {{}, GitOperation::None, result.error.isEmpty()
            ? QCoreApplication::translate("GitWorker", "Could not read Git status.") : result.error};
    }
    return {parseGitStatus(result.data), detectGitOperation(context.gitDir), {}};
}

}  // namespace je
