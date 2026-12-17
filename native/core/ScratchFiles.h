#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

#include <atomic>

namespace je {

struct ScratchEntry {
    QString name;
    QDateTime modified;
};

struct ScratchListing {
    QList<ScratchEntry> files;
    bool truncated = false;
};

struct ScratchCreation {
    QString path;
    QString error;
};

ScratchCreation createScratch(const QString& directory, const QString& extension, const std::atomic_bool& cancel);
ScratchListing recentScratches(const QString& directory, const std::atomic_bool& cancel, int limit = 10000);

}  // namespace je
