#pragma once

#include <QList>
#include <QStringList>
#include <QStringView>

#include <atomic>

namespace je {

/// 既限制輸入，也限制細小欄位的數量，以免分隔符號密集的檔案展開後佔用過多記憶體。
/// Bound both input bytes and cells to cap expansion of delimiter-heavy files.
inline constexpr int kMaxChartBytes = 2 * 1024 * 1024;
inline constexpr int kMaxChartRows = 20000;
inline constexpr int kMaxChartColumns = 64;
inline constexpr int kMaxChartCells = 120000;
inline constexpr int kMaxChartPoints = 1200;

struct ChartColumn {
    QString name;
    QStringList labels;
    QList<double> values;
    bool numeric() const { return !values.isEmpty(); }
};

struct ChartTable {
    enum class Error { None, Cancelled, CannotRead, TooLarge, InvalidUtf8, InvalidQuote, InvalidWidth, NoNumbers };
    Error error = Error::None;
    int record = 0;
    int rows = 0;
    int defaultX = -1;
    int defaultY = -1;
    QList<ChartColumn> columns;
};

struct ChartPoint {
    double x;
    double y;
    QString label;
    int row = 0;
    bool gap = false;
};

struct ChartSeries {
    QString xName;
    QString yName;
    QList<ChartPoint> points;
    bool categorical = false;
    int total = 0;
    int missing = 0;
};

/// 這三個操作都在工作執行緒進行。x = -1 代表列號，空白數值會在折線之間留下間隔。
/// Worker-only. Use x = -1 for row numbers. Missing values break line segments.
ChartTable parseChartData(QStringView text, const std::atomic_bool& cancel);
ChartTable readChartData(const QString& path, const std::atomic_bool& cancel);
ChartSeries chartSeries(const ChartTable& table, int x, int y, const std::atomic_bool& cancel);

}  // namespace je
