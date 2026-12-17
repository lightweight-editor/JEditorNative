#pragma once

#include "core/GitParse.h"

#include <QSet>

#include <atomic>

namespace je {

struct TextComparison {
    QStringList left;
    QStringList right;
    QList<DiffHunk> hunks;
    bool coarse = false;
};

TextComparison compareText(const QString& left, const QString& right);

// 缺少摘要代表這一側沒有檔案，空檔本身也會有摘要。
// A missing digest means no file on this side. Even an empty file has a digest.
struct ComparedFile {
    QString relative;
    QByteArray left;
    QByteArray right;
};

struct FolderComparison {
    QString left;
    QString right;
    QList<ComparedFile> differences;
    int identical = 0;
    int skipped = 0;
    QString error;
};

enum class CopyDirection { ToRight, ToLeft };

struct FileTransfer {
    QString source;
    QString destination;
    QByteArray sourceHash;
    QByteArray destinationHash;
};

struct TransferResult {
    int copied = 0;
    QString error;
};

// 掃描與寫入要在背景執行。每個檔案替換前會再核對兩端摘要。
// Run scans and copies on a worker. Each replacement rechecks both fingerprints.
FolderComparison compareFolders(const QString& left, const QString& right, const std::atomic_bool& cancel);
QList<FileTransfer> planTransfers(const FolderComparison& folders, const QList<int>& selected, CopyDirection direction);
TransferResult copyComparedFiles(const QList<FileTransfer>& transfers, const QStringList& protectedPaths,
                                 const std::atomic_bool& cancel);

struct TextSnapshot {
    QString path;
    QString text;
    QString encoding;
    QString separator;
    QByteArray digest;
    QString error;
};

TextSnapshot readComparisonFile(const QString& path, bool editable);

}  // namespace je
