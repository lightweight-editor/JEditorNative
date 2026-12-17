#include "core/RefactorPlan.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QSaveFile>
#include <QTemporaryFile>

#include <algorithm>

namespace je {

struct RefactorJournal {
    QString root;
    QList<RefactorOperation> inverse;
};

namespace {

using Kind = RefactorOperation::Kind;
using State = RefactorCommit::State;
using Versions = QHash<QString, QByteArray>;

constexpr qint64 kMaxFileBytes = 1024 * 1024;
constexpr qint64 kMaxPlanBytes = 4 * kMaxFileBytes;
constexpr int kMaxOperations = 256;
constexpr int kMaxEntries = 4096;

// 只序列化同時寫入的重構。其他執行、分析與預覽都可以並行。
// Only refactoring commits share this lock. Running, analyzing and previewing stay independent.
QMutex commitMutex;

QByteArray digest(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

std::optional<QByteArray> original(const QString& path, const QByteArray& version) {
    QFile file(path);
    if (version.isEmpty() || !QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    auto data = file.read(kMaxFileBytes + 1);
    if (data.size() > kMaxFileBytes || file.error() != QFile::NoError || digest(data) != version) {
        return {};
    }
    return data;
}

bool matchesTree(const QString& path, const Versions& expected, const std::atomic_bool& cancel) {
    const QDir root(path);
    if (!root.exists() || expected.size() > kMaxEntries) {
        return false;
    }
    QDirIterator it(path, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    qsizetype seen = 0;
    while (it.hasNext()) {
        const auto info = it.nextFileInfo();
        const auto item = expected.constFind(root.relativeFilePath(info.filePath()));
        if (cancel.load() || item == expected.cend() || info.isSymLink() || info.isJunction()) {
            return false;
        }
        if (item->isEmpty() ? !info.isDir() : !original(info.filePath(), *item).has_value()) {
            return false;
        }
        ++seen;
    }
    return seen == expected.size();
}

bool matches(const RefactorOperation& op, const std::atomic_bool& cancel) {
    return op.tree ? matchesTree(op.path, *op.tree, cancel) : original(op.path, op.version).has_value();
}

bool exists(const QString& path) {
    const QFileInfo info(path);
    return info.exists() || info.isSymLink() || info.isJunction();
}

bool isEmptyFolder(const QString& path) {
    QDirIterator it(path, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    return QFileInfo(path).isDir() && !it.hasNext();
}

bool checkOperation(const RefactorPlan& plan, const RefactorOperation& op, const std::atomic_bool& cancel) {
    if (!refactorPathAllowed(plan.root, op.path)) {
        return false;
    }
    const auto editor = plan.buffers.constFind(pathKey(op.path));
    switch (op.kind) {
    case Kind::Write:
        return !op.tree && original(op.path, op.version).has_value()
               && (editor == plan.buffers.cend() ? QFileInfo(op.path).isWritable() : *editor == op.before);
    case Kind::Create:
    case Kind::MakeDirectory:
        return editor == plan.buffers.cend() && !exists(op.path);
    case Kind::Move:
        return refactorPathAllowed(plan.root, op.target) && !exists(op.target) && !plan.buffers.contains(pathKey(op.target))
               && !pathKey(op.target).startsWith(pathKey(op.path) + u'/') && matches(op, cancel);
    case Kind::Remove:
        // 只允許轉換完成後移除空的套件資料夾，不接受輔助程式要求刪除一般檔案。
        // Only remove an emptied package directory after a conversion. Never delete a source file.
        return op.tree && op.tree->size() == 1 && op.tree->contains(QStringLiteral("__init__.py"))
               && matches(op, cancel);
    }
    return false;
}

QString conflict(const RefactorPlan& plan, const std::atomic_bool& cancel) {
    if (!refactorPathAllowed(plan.root, plan.source) || !plan.changes.error.isEmpty()
        || plan.changes.operations.isEmpty() || plan.changes.operations.size() > kMaxOperations
        || (!plan.changes.sourceVersion.isEmpty() && !original(plan.source, plan.changes.sourceVersion))) {
        return plan.source;
    }
    qint64 size = 0;
    for (const auto& operation : plan.changes.operations) {
        size += operation.bytes.size();
        if (cancel.load() || operation.bytes.size() > kMaxFileBytes || size > kMaxPlanBytes
            || !checkOperation(plan, operation, cancel)) {
            return operation.path;
        }
    }
    return {};
}

bool writeFile(const RefactorOperation& op, RefactorOperation& undo, const std::atomic_bool& cancel) {
    QSaveFile file(op.path);
    if (!file.open(QIODevice::WriteOnly) || file.write(op.bytes) != op.bytes.size()) {
        return false;
    }
    const auto before = original(op.path, op.version);
    if (!before || cancel.load() || !file.commit()) {
        return false;
    }
    undo.kind = Kind::Write;
    undo.bytes = *before;
    undo.version = digest(op.bytes);
    return true;
}

bool createFile(const RefactorOperation& op, RefactorOperation& undo, const std::atomic_bool& cancel) {
    // QSaveFile 會覆蓋同名檔案。新檔先暫存，最後以不覆寫的 rename 發佈。
    // Unlike a replacement, creation must fail if someone took the name while the job was running.
    QTemporaryFile file(op.path + QStringLiteral(".XXXXXX"));
    if (!file.open() || file.write(op.bytes) != op.bytes.size() || !file.flush() || cancel.load() || !file.rename(op.path)) {
        return false;
    }
    file.setAutoRemove(false);
    undo.kind = Kind::Remove;
    undo.version = digest(op.bytes);
    return true;
}

bool apply(const QString& root, const RefactorOperation& op, RefactorOperation& undo, const std::atomic_bool& cancel) {
    if (cancel.load() || !refactorPathAllowed(root, op.path)) {
        return false;
    }
    undo.path = op.path;
    switch (op.kind) {
    case Kind::Write:
        return writeFile(op, undo, cancel);
    case Kind::Create:
        return createFile(op, undo, cancel);
    case Kind::MakeDirectory:
        undo.kind = Kind::Remove;
        return QDir().mkdir(op.path);
    case Kind::Move:
        if (!refactorPathAllowed(root, op.target) || exists(op.target) || !matches(op, cancel) || cancel.load()
            || !QDir().rename(op.path, op.target)) {
            return false;
        }
        undo = op;
        std::swap(undo.path, undo.target);
        return true;
    case Kind::Remove:
        undo.kind = Kind::MakeDirectory;
        return isEmptyFolder(op.path) && QDir().rmdir(op.path);
    }
    return false;
}

bool rollback(const RefactorJournal& journal) {
    const std::atomic_bool cancel{false};
    bool ok = true;
    for (auto it = journal.inverse.crbegin(); it != journal.inverse.crend(); ++it) {
        if (it->kind == Kind::Remove && !it->version.isEmpty()) {
            if (!refactorPathAllowed(journal.root, it->path) || !original(it->path, it->version) || !QFile::remove(it->path)) {
                ok = false;
            }
            continue;
        }
        RefactorOperation unused;
        if (!apply(journal.root, *it, unused, cancel)) {
            ok = false;
        }
    }
    return ok;
}

void adjustMovedVersions(RefactorOperation& operation, const Versions& written) {
    if (operation.tree) {
        const QDir folder(operation.path);
        for (auto it = operation.tree->begin(); it != operation.tree->end(); ++it) {
            it.value() = written.value(pathKey(folder.filePath(it.key())), it.value());
        }
    } else {
        operation.version = written.value(pathKey(operation.path), operation.version);
    }
}

}  // namespace

bool refactorPathAllowed(const QString& root, const QString& path) {
    if (root.isEmpty() || !QDir::isAbsolutePath(path) || path.contains(QChar::Null)) {
        return false;
    }
    const QString project = pathKey(root);
    if (pathKey(QFileInfo(root).canonicalFilePath()) != project) {
        return false;
    }
    const QString absolute = QDir::fromNativeSeparators(path);
    const auto prefix = project.endsWith(u'/') ? project : project + u'/';
    if (QDir::cleanPath(absolute) != absolute || !pathKey(absolute).startsWith(prefix)) {
        return false;
    }
    QString current = absolute;
    while (pathKey(current) != project) {
        const QFileInfo info(current);
        if (info.isJunction() || info.isSymLink() || info.fileName().contains(u':') || info.fileName().endsWith(u' ')
            || info.fileName().endsWith(u'.') || info.absolutePath() == current) {
            return false;
        }
        current = info.absolutePath();
    }
    return true;
}

RefactorCommit commitRefactoring(const RefactorPlan& plan, const std::atomic_bool& cancel) {
    QMutexLocker lock(&commitMutex);
    if (auto path = conflict(plan, cancel); cancel.load() || !path.isEmpty() || plan.source.isEmpty()) {
        return {cancel.load() ? State::Cancelled : State::Conflict, path};
    }
    auto journal = std::make_shared<RefactorJournal>();
    journal->root = plan.root;
    Versions written;
    for (auto op : plan.changes.operations) {
        const auto key = pathKey(op.path);
        if (op.kind == Kind::Write && plan.buffers.contains(key)) {
            continue;
        }
        if (op.kind == Kind::Move) {
            adjustMovedVersions(op, written);
        }
        RefactorOperation undo;
        if (!apply(plan.root, op, undo, cancel)) {
            const auto state = cancel.load() ? State::Cancelled : State::Conflict;
            return {rollback(*journal) ? state : State::Partial, op.path};
        }
        if (op.kind == Kind::Write) {
            written.insert(key, undo.version);
        }
        journal->inverse.append(std::move(undo));
    }
    if (cancel.load()) {
        return {rollback(*journal) ? State::Cancelled : State::Partial, plan.source};
    }
    return {State::Applied, {}, journal};
}

bool revertRefactoring(const RefactorCommit& commit) {
    QMutexLocker lock(&commitMutex);
    return commit.journal && rollback(*commit.journal);
}

}  // namespace je
