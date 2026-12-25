#include "core/OwnEdits.h"

#include "core/Checkpoints.h"
#include "core/Comparison.h"
#include "core/MergeConflicts.h"
#include "core/Review.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <algorithm>

namespace je {

namespace {

constexpr char kFolder[] = "/own";
constexpr quint32 kFormat = 1;
/// 每個檔案最多記這麼多筆，再舊的丟掉，那些地方就又要看 / Edits kept per file. Older ones are dropped and those places need a look again.
constexpr int kMaxEdits = 32;
constexpr int kMaxAgeDays = 30;

QString folderOf(const CheckpointStore& store) {
    return store.folder + QLatin1StringView(kFolder);
}

QString fileOf(const CheckpointStore& store, const QString& path) {
    return folderOf(store) + u'/' + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex());
}

void writeOwnEdits(const CheckpointStore& store, const QString& path, const QList<OwnEdit>& edits) {
    const QString name = fileOf(store, path);
    if (edits.isEmpty()) {
        QFile::remove(name);
        return;
    }
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    out << kFormat << static_cast<quint32>(edits.size());
    for (const OwnEdit& edit : edits) {
        out << static_cast<quint8>(edit.kind) << edit.before.toUtf8() << edit.after.toUtf8();
    }
    QSaveFile file(name);
    const QByteArray packed = qCompress(bytes);
    if (QDir().mkpath(folderOf(store)) && file.open(QIODevice::WriteOnly) && file.write(packed) == packed.size()) {
        file.commit();
    }
}

/// 相鄰也算碰到：中間沒有不變的行，就分不清是誰的 / Neighbours count as touching: without an unchanged line between them it is
/// not clear whose they are.
bool touch(const DiffHunk& a, const DiffHunk& b) {
    return a.currentStart <= b.currentStart + b.currentCount && b.currentStart <= a.currentStart + a.currentCount;
}

}  // namespace

void appendOwnEdit(QList<OwnEdit>& edits, OwnEdit edit) {
    if (edit.before == edit.after) {
        return;
    }
    const bool follows = !edits.isEmpty() && edits.last().kind == edit.kind;
    if (follows && edit.kind == OwnEdit::Kind::Typed && edits.last().after == edit.before) {
        edits.last().after = std::move(edit.after);
        if (edits.last().before == edits.last().after) {
            edits.removeLast();
        }
        return;
    }
    if (follows && edit.kind == OwnEdit::Kind::Seen && edits.last().after == edit.after) {
        edits.removeLast();
    }
    edits.append(std::move(edit));
    if (edits.size() > kMaxEdits) {
        edits.removeFirst();
    }
}

QString withOwnEdits(const QString& base, const QList<OwnEdit>& edits) {
    QString result = base;
    for (const OwnEdit& edit : edits) {
        if (edit.before == result) {
            result = edit.after;
            continue;
        }
        QStringList lines;
        for (const MergeChunk& chunk : mergeThreeWay(edit.before, result, edit.after).chunks) {
            lines += chunk.kind == MergeChunk::Kind::Conflict ? chunk.yours : chunk.merged();
        }
        result = lines.join(u'\n');
    }
    return result;
}

QSet<int> ownChanges(const QString& before, const QString& after, const QList<DiffHunk>& changes, const QList<OwnEdit>& edits) {
    const QString known = withOwnEdits(before, edits);
    if (known == before) {
        return {};
    }
    const TextComparison rest = compareText(known, after);
    const auto touched = [&changes](const DiffHunk& hunk) {
        return std::any_of(changes.cbegin(), changes.cend(), [&hunk](const DiffHunk& change) { return touch(hunk, change); });
    };
    // 別人的修改對不上畫面上的任何一處，就不知道它被併到哪裡，整個檔案都要看
    // When a change by somebody else matches none of those on screen, there is no telling where it went, so all of them need a look.
    if (rest.coarse || !std::all_of(rest.hunks.cbegin(), rest.hunks.cend(), touched)) {
        return {};
    }
    QSet<int> own;
    for (int i = 0; i < changes.size(); ++i) {
        if (std::none_of(rest.hunks.cbegin(), rest.hunks.cend(), [&change = changes.at(i)](const DiffHunk& hunk) { return touch(hunk, change); })) {
            own.insert(i);
        }
    }
    return own;
}

QString withoutChanges(const QString& before, const QString& after, const QList<DiffHunk>& changes) {
    const QStringList old = before.split(u'\n');
    const QStringList current = after.split(u'\n');
    QStringList lines;
    int next = 0;
    for (const DiffHunk& change : changes) {
        lines += current.mid(next, change.currentStart - next);
        lines += old.mid(change.baseStart, change.baseCount);
        next = change.currentStart + change.currentCount;
    }
    return (lines + current.mid(next)).join(u'\n');
}

QString pathInStore(const CheckpointStore& store, const QString& file) {
    const auto inside = [](const QString& root, const QString& path) {
        const QString relative = root.isEmpty() || path.isEmpty() ? QString() : QDir(root).relativeFilePath(path);
        return relative.startsWith(QStringLiteral("../")) || QDir::isAbsolutePath(relative) ? QString() : relative;
    };
    const QString direct = inside(store.git.root, file);
    // Git 回報的根目錄可能已解開連結 / The root that Git reports may have its links resolved.
    return direct.isEmpty() ? inside(QFileInfo(store.git.root).canonicalFilePath(), QFileInfo(file).canonicalFilePath()) : direct;
}

QList<OwnEdit> readOwnEdits(const CheckpointStore& store, const QString& path) {
    QFile file(fileOf(store, path));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray bytes = qUncompress(file.readAll());
    QDataStream in(bytes);
    in.setVersion(QDataStream::Qt_6_0);
    quint32 format = 0;
    quint32 count = 0;
    in >> format >> count;
    QList<OwnEdit> edits;
    for (quint32 i = 0; format == kFormat && i < std::min<quint32>(count, kMaxEdits); ++i) {
        quint8 kind = 0;
        QByteArray before;
        QByteArray after;
        in >> kind >> before >> after;
        if (in.status() != QDataStream::Ok || kind > static_cast<quint8>(OwnEdit::Kind::Reverted)) {
            return {};
        }
        edits.append({QString::fromUtf8(before), QString::fromUtf8(after), static_cast<OwnEdit::Kind>(kind)});
    }
    return edits;
}

void recordOwnEdit(const CheckpointStore& store, const QString& path, OwnEdit edit) {
    if (!store.isValid() || path.isEmpty() || edit.before.size() > kMaxOwnBytes || edit.after.size() > kMaxOwnBytes) {
        return;
    }
    const QList<OwnEdit> old = readOwnEdits(store, path);
    QList<OwnEdit> edits = old;
    appendOwnEdit(edits, std::move(edit));
    if (edits != old) {
        writeOwnEdits(store, path, edits);
    }
}

void recordSaves(const CheckpointStore& store, const QString& file, const QList<SavedText>& saves) {
    if (!store.isValid()) {
        return;
    }
    const QString path = pathInStore(store, file);
    for (const SavedText& save : saves) {
        if (!save.before.contains('\0') && !save.after.contains('\0')) {
            recordOwnEdit(store, path, {reviewText(save.before), reviewText(save.after), OwnEdit::Kind::Typed});
        }
    }
}

void dropRevert(const CheckpointStore& store, const QString& path, const OwnEdit& revert) {
    QList<OwnEdit> edits = readOwnEdits(store, path);
    if (!edits.isEmpty() && edits.last() == revert) {
        edits.removeLast();
        writeOwnEdits(store, path, edits);
    }
}

void clearOwnEdits(const CheckpointStore& store) {
    QDir(folderOf(store)).removeRecursively();
}

void pruneOwnEdits(const CheckpointStore& store, const QDateTime& now) {
    for (const QFileInfo& file : QDir(folderOf(store)).entryInfoList(QDir::Files)) {
        if (file.lastModified().daysTo(now) > kMaxAgeDays) {
            QFile::remove(file.filePath());
        }
    }
}

}  // namespace je
