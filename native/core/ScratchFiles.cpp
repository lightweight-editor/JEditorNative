#include "core/ScratchFiles.h"

#include <QCoreApplication>
#include <QDirIterator>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>

namespace je {
namespace {

constexpr int kNumberedNames = 1000;
constexpr int kExtensionLimit = 64;

bool safeDirectory(const QString& directory) {
    const QFileInfo info(directory);
    return !directory.isEmpty() && !info.isRoot() && !info.isSymLink() && !info.isJunction() && !info.isShortcut();
}

bool newestFirst(const ScratchEntry& a, const ScratchEntry& b) {
    return a.modified == b.modified ? a.name < b.name : a.modified > b.modified;
}

}  // namespace

ScratchCreation createScratch(const QString& directory, const QString& extension, const std::atomic_bool& cancel) {
    // 副檔名可能來自外掛，不能讓它變成路徑。
    // A plugin supplies the suffix. Do not interpret it as a path.
    static const QRegularExpression valid(QStringLiteral(R"(\A[\p{L}\p{N}][\p{L}\p{N}_+#-]*(?:\.[\p{L}\p{N}_+#-]+)*\z)"));
    if (cancel || extension.size() > kExtensionLimit || !valid.match(extension).hasMatch() || !safeDirectory(directory)
        || !QDir().mkpath(directory)) {
        return {{}, QCoreApplication::translate("ScratchFiles", "Check the scratch folder and file extension.")};
    }
    const QDir dir(directory);
    for (int number = 1; !cancel; ++number) {
        const QString id = number <= kNumberedNames ? QString::number(number) : QUuid::createUuid().toString(QUuid::Id128);
        QFile file(dir.filePath(QStringLiteral("scratch_%1.%2").arg(id, extension)));
        // 建立的是空檔，NewOnly 以單一步驟保留名稱，平行建立不會覆寫既有檔案。
        // An empty file needs a single exclusive reservation. Concurrent creators must never replace it.
        if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            file.close();
            return {file.fileName(), {}};
        }
        const QFileInfo entry(file);
        if (number > kNumberedNames || (!entry.exists() && !entry.isSymLink())) {
            return {{}, file.errorString()};
        }
    }
    return {};
}

ScratchListing recentScratches(const QString& directory, const std::atomic_bool& cancel, int limit) {
    ScratchListing result;
    if (limit <= 0 || !safeDirectory(directory)) {
        return result;
    }
    auto& files = result.files;
    QDirIterator it(directory, QDir::Files | QDir::NoSymLinks);
    while (!cancel && it.hasNext()) {
        const auto info = it.nextFileInfo();
        if (info.isShortcut() || info.isJunction()) {
            continue;
        }
        ScratchEntry entry{info.fileName(), info.lastModified()};
        if (files.size() == limit) {
            result.truncated = true;
            if (!newestFirst(entry, files.first())) {
                continue;
            }
            std::pop_heap(files.begin(), files.end(), newestFirst);
            files.removeLast();
        }
        files.append(std::move(entry));
        std::push_heap(files.begin(), files.end(), newestFirst);
    }
    if (cancel) {
        return {};
    }
    std::sort_heap(files.begin(), files.end(), newestFirst);
    return result;
}

}  // namespace je
