#include "ui/PlotImages.h"

#include <QApplicationStatic>
#include <QCoreApplication>
#include <QDirIterator>
#include <QFile>
#include <QImageReader>
#include <QSaveFile>
#include <QThreadPool>

#include <set>

namespace je {
namespace {

constexpr int kDimensionLimit = 8192;
constexpr qint64 kPixels = 8 * 1024 * 1024;
constexpr qint64 kFileBytes = 16 * 1024 * 1024;
constexpr qint64 kBlock = 64 * 1024;

bool ordinaryFile(const QFileInfo& file) {
    return file.isFile() && !file.isSymLink() && !file.isJunction() && !file.isShortcut();
}

bool validPlot(const QString& path) {
    const QFileInfo entry(path);
    return ordinaryFile(entry) && entry.size() > 0 && entry.size() <= kFileBytes
           && entry.suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) == 0;
}

bool supportedSize(const QSize& size) {
    return !size.isEmpty() && size.width() <= kDimensionLimit && size.height() <= kDimensionLimit
           && static_cast<qint64>(size.width()) * size.height() <= kPixels;
}

}  // namespace

namespace {

// 解碼原圖時的瞬間用量遠大於縮圖，同一時間只解碼一張。
// Decode only one original at a time. Peak use is much higher than the thumbnail cache.
// 隨 QApplication 一起銷毀，不是在行程結束時：那時工作執行緒已被系統終止，解構會永遠等下去。
// Destroyed with QApplication rather than at process exit, when Windows has already ended the worker
// threads and the destructor would wait for them forever.
struct Pool final : QThreadPool {
    Pool() { setMaxThreadCount(1); }
};

Q_APPLICATION_STATIC(Pool, plotWorkersInstance)

}  // namespace

QThreadPool* plotWorkers() {
    return plotWorkersInstance();
}

QImage readPlot(const QString& path, QSize target) {
    if (!validPlot(path)) {
        return {};
    }
    QImageReader reader(path, "png");
    reader.setAutoDetectImageFormat(false);
    const auto size = reader.size();
    if (!supportedSize(size)) {
        return {};
    }
    if (!target.isEmpty() && (size.width() > target.width() || size.height() > target.height())) {
        reader.setScaledSize(size.scaled(target, Qt::KeepAspectRatio).expandedTo({1, 1}));
    }
    return reader.read();
}

void removePlot(const QString& path) {
    if (ordinaryFile(QFileInfo(path))) {
        QFile::remove(path);
    }
}

PlotBatch readPlots(const QString& folder, const QSet<QString>& known, int side, int limit, const std::atomic_bool& cancel) {
    PlotBatch batch;
    const QFileInfo base(folder);
    if (limit <= 0 || !base.isDir() || base.isSymLink() || base.isJunction()) {
        return batch;
    }
    // 後端以時間戳記命名。多保留一批候選，容許損壞的輸出混在新圖當中。
    // The backend names files by timestamp. Keep a spare batch in case newer outputs are invalid.
    std::set<QString> files;
    QDirIterator entries(folder, {"*.png"}, QDir::Files | QDir::NoSymLinks);
    while (!cancel && entries.hasNext()) {
        const auto entry = entries.nextFileInfo();
        if (!ordinaryFile(entry)) {
            continue;
        }
        files.insert(entry.filePath());
        if (files.size() > static_cast<size_t>(limit) * 2) {
            removePlot(*files.begin());
            files.erase(files.begin());
        }
    }
    for (auto it = files.crbegin(); !cancel && it != files.crend(); ++it) {
        const auto& path = *it;
        if (batch.retained.size() >= limit) {
            removePlot(path);
            continue;
        }
        if (!known.contains(path)) {
            auto image = readPlot(path, {side, side});
            if (image.isNull()) {
                ++batch.invalid;
                continue;
            }
            batch.thumbnails.insert(path, std::move(image));
        }
        batch.retained.insert(path);
    }
    return batch;
}

QString savePlot(const QString& path, const QString& destination, const std::atomic_bool& cancel) {
    QFile input(path);
    if (!validPlot(path) || !input.open(QIODevice::ReadOnly)) {
        return QCoreApplication::translate("PlotsPanel", "The selected plot is no longer available.");
    }
    // 已開啟的來源也要驗證，避免選圖與確認儲存之間被換成其他檔案。
    // Validate the open source again. Its contents may have changed after the save dialog opened.
    QImageReader reader(&input, "png");
    reader.setAutoDetectImageFormat(false);
    reader.setScaledSize(QSize(1, 1));
    if (!supportedSize(reader.size()) || reader.read().isNull() || !input.seek(0)) {
        return QCoreApplication::translate("PlotsPanel", "The selected plot is no longer available.");
    }
    QSaveFile output(destination);
    if (!output.open(QIODevice::WriteOnly)) {
        return output.errorString();
    }
    qint64 remaining = input.size();
    if (remaining <= 0 || remaining > kFileBytes) {
        return QCoreApplication::translate("PlotsPanel", "The selected plot is no longer available.");
    }
    while (remaining && !cancel) {
        const auto data = input.read(std::min(remaining, kBlock));
        if (data.isEmpty() || output.write(data) != data.size()) {
            return data.isEmpty() ? input.errorString() : output.errorString();
        }
        remaining -= data.size();
    }
    if (cancel) {
        return QCoreApplication::translate("PlotsPanel", "Export cancelled.");
    }
    return output.commit() ? QString() : output.errorString();
}

}  // namespace je
