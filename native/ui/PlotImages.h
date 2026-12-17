#pragma once

#include <QImage>
#include <QMap>
#include <QSet>

#include <atomic>

class QThreadPool;

namespace je {

struct PlotBatch {
    QMap<QString, QImage> thumbnails;
    QSet<QString> retained;
    int invalid = 0;
};

QThreadPool* plotWorkers();
PlotBatch readPlots(const QString& folder, const QSet<QString>& known, int side, int limit, const std::atomic_bool& cancel);
QImage readPlot(const QString& path, QSize target = {});
QString savePlot(const QString& path, const QString& destination, const std::atomic_bool& cancel);
void removePlot(const QString& path);

}  // namespace je
