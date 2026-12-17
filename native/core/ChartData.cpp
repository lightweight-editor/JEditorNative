#include "core/ChartData.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace je {

namespace {

using Error = ChartTable::Error;
using Records = QList<QStringList>;
constexpr int kMaxField = 4096;
constexpr int kMaxLabel = 120;

QChar separator(QStringView text, const std::atomic_bool& cancel) {
    bool quoted = false;
    bool any = false;
    for (const auto ch : text) {
        if (cancel) {
            break;
        }
        if (ch == u'"') {
            quoted = !quoted;
        } else if (!quoted && ch == u'\t') {
            return u'\t';
        } else if (!quoted && any && (ch == u'\r' || ch == u'\n')) {
            break;
        }
        any |= !ch.isSpace();
    }
    return u',';
}

Error appendRow(Records& rows, QStringList fields) {
    if (fields.size() == 1 && fields.first().isEmpty()) {
        return Error::None;
    }
    if (!rows.isEmpty() && rows.first().size() != fields.size()) {
        return Error::InvalidWidth;
    }
    // 第一列可能是欄名，判斷完再檢查一次 / Allow a potential header and check again after detection.
    if (rows.size() > kMaxChartRows || rows.size() * fields.size() > kMaxChartCells) {
        return Error::TooLarge;
    }
    rows.append(std::move(fields));
    return Error::None;
}

Error tokenize(QStringView text, Records& rows, const std::atomic_bool& cancel) {
    const auto delimiter = separator(text, cancel);
    QStringList fields;
    QString field;
    bool quoted = false;
    bool closed = false;
    for (qsizetype i = 0; i <= text.size(); ++i) {
        if (cancel || field.size() > kMaxField) {
            return cancel ? Error::Cancelled : Error::TooLarge;
        }
        const QChar ch = i < text.size() ? text[i] : QChar(u'\n');
        if (quoted) {
            if (ch != u'"') {
                field.append(ch);
            } else if (i + 1 < text.size() && text[i + 1] == u'"') {
                field.append(ch);
                ++i;
            } else {
                quoted = false;
                closed = true;
            }
        } else if (ch == delimiter || ch == u'\n' || ch == u'\r') {
            if (fields.size() >= kMaxChartColumns) {
                return Error::TooLarge;
            }
            fields.append(field.trimmed());
            field.clear();
            closed = false;
            if (ch != delimiter) {
                if (const auto error = appendRow(rows, std::move(fields)); error != Error::None) {
                    return error;
                }
                fields.clear();
                if (ch == u'\r' && i + 1 < text.size() && text[i + 1] == u'\n') {
                    ++i;
                }
            }
        } else if (closed) {
            if (!ch.isSpace()) {
                return Error::InvalidQuote;
            }
        } else if (ch == u'"') {
            if (!field.trimmed().isEmpty()) {
                return Error::InvalidQuote;
            }
            quoted = true;
        } else {
            field.append(ch);
        }
    }
    return quoted ? Error::InvalidQuote : Error::None;
}

double number(const QString& text) {
    bool ok = false;
    const double value = text.toDouble(&ok);
    return ok && std::isfinite(value) ? value : std::numeric_limits<double>::quiet_NaN();
}

QString label(const QString& field) {
    const auto text = field.simplified();
    if (text.size() <= kMaxLabel) {
        return text;
    }
    return text.left(kMaxLabel - (text[kMaxLabel - 1].isHighSurrogate() ? 1 : 0)) + u'…';
}

ChartColumn makeColumn(const Records& rows, int column, bool header, const std::atomic_bool& cancel) {
    ChartColumn result;
    if (header) {
        result.name = label(rows.first().at(column));
    }
    if (result.name.isEmpty()) {
        result.name = QCoreApplication::translate("Charts", "Column %1").arg(column + 1);
    }
    const int start = header ? 1 : 0;
    result.values.reserve(rows.size() - start);
    bool numeric = false;
    for (int row = start; row < rows.size() && !cancel; ++row) {
        const auto& field = rows[row][column];
        const double value = number(field);
        if (!field.isEmpty() && !std::isfinite(value)) {
            numeric = false;
            break;
        }
        numeric |= std::isfinite(value);
        result.values.append(value);
    }
    if (!numeric) {
        result.values = {};
        result.labels.reserve(rows.size() - start);
        for (int row = start; row < rows.size() && !cancel; ++row) {
            result.labels.append(label(rows[row][column]));
        }
    }
    return result;
}

QList<ChartPoint> sample(const QList<ChartPoint>& points, const std::atomic_bool& cancel) {
    if (points.size() <= kMaxChartPoints) {
        return points;
    }
    // 各區間保留兩軸的極值；依原始順序連線，跨越空值時仍要斷線。
    // Keep extrema on both axes in each bucket, in source order, without bridging missing samples.
    constexpr int kBuckets = (kMaxChartPoints - 2) / 4;
    const int last = static_cast<int>(points.size() - 1);
    const int width = (last - 1 + kBuckets - 1) / kBuckets;
    QList<ChartPoint> result;
    result.reserve(kMaxChartPoints);
    result.append(points.first());
    int previous = 0;
    const auto retain = [&](int index) {
        if (index <= previous) {
            return;
        }
        auto point = points[index];
        while (++previous < index) {
            point.gap |= points[previous].gap;
        }
        result.append(std::move(point));
    };
    for (int start = 1; start < last && !cancel; start += width) {
        std::array<int, 4> bounds{start, start, start, start};
        for (int i = start + 1; i < std::min(last, start + width); ++i) {
            if (points[i].x < points[bounds[0]].x) bounds[0] = i;
            if (points[i].x > points[bounds[1]].x) bounds[1] = i;
            if (points[i].y < points[bounds[2]].y) bounds[2] = i;
            if (points[i].y > points[bounds[3]].y) bounds[3] = i;
        }
        std::sort(bounds.begin(), bounds.end());
        for (const int index : bounds) {
            retain(index);
        }
    }
    retain(last);
    return cancel ? QList<ChartPoint>{} : result;
}

}  // namespace

ChartTable parseChartData(QStringView text, const std::atomic_bool& cancel) {
    if (cancel || text.size() > kMaxChartBytes) {
        return {cancel ? Error::Cancelled : Error::TooLarge};
    }
    if (text.startsWith(QChar::ByteOrderMark)) {
        text = text.sliced(1);
    }
    Records rows;
    if (auto error = tokenize(text, rows, cancel); error != Error::None) {
        return {error, static_cast<int>(rows.size()) + 1};
    }
    if (rows.isEmpty()) {
        return {Error::NoNumbers};
    }
    const auto& first = rows.constFirst();
    const bool header = std::none_of(first.begin(), first.end(), [](const QString& cell) {
        return std::isfinite(number(cell));
    });
    ChartTable result;
    result.rows = static_cast<int>(rows.size()) - (header ? 1 : 0);
    if (result.rows > kMaxChartRows || result.rows * first.size() > kMaxChartCells) {
        return {Error::TooLarge};
    }
    for (int index = 0; index < first.size(); ++index) {
        auto column = makeColumn(rows, index, header, cancel);
        if (cancel) {
            return {Error::Cancelled};
        }
        if (column.numeric() && (result.defaultY < 0 || result.defaultY == 0)) {
            result.defaultY = index;
        }
        result.columns.append(std::move(column));
    }
    if (result.defaultY < 0) {
        return {Error::NoNumbers};
    }
    if (result.columns.size() > 1) {
        result.defaultX = result.defaultY == 0 ? 1 : 0;
    }
    return result;
}

ChartTable readChartData(const QString& path, const std::atomic_bool& cancel) {
    if (cancel) {
        return {Error::Cancelled};
    }
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        return {Error::CannotRead};
    }
    const auto bytes = file.read(kMaxChartBytes + 1);
    if (bytes.size() > kMaxChartBytes || file.error() != QFile::NoError) {
        return {bytes.size() > kMaxChartBytes ? Error::TooLarge : Error::CannotRead};
    }
    QStringDecoder decode(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString text = decode(bytes);
    if (decode.hasError() || text.contains(QChar::Null)) {
        return {Error::InvalidUtf8};
    }
    return parseChartData(text, cancel);
}

ChartSeries chartSeries(const ChartTable& table, int x, int y, const std::atomic_bool& cancel) {
    const auto& columns = table.columns;
    if (cancel || x < -1 || x >= columns.size() || y < 0 || y >= columns.size() || !columns[y].numeric()) {
        return {};
    }
    ChartSeries series;
    series.xName = x < 0 ? QCoreApplication::translate("Charts", "Row") : columns[x].name;
    series.yName = columns[y].name;
    series.categorical = x >= 0 && !columns[x].numeric();
    QList<ChartPoint> points;
    points.reserve(table.rows);
    bool gap = false;
    for (int row = 0; row < table.rows; ++row) {
        if (cancel) {
            return {};
        }
        const double xValue = x < 0 || series.categorical ? row + 1 : columns[x].values[row];
        const double yValue = columns[y].values[row];
        if (!std::isfinite(xValue) || !std::isfinite(yValue)) {
            ++series.missing;
            gap = true;
            continue;
        }
        const QString text = series.categorical ? columns[x].labels[row] : QString();
        points.append({xValue, yValue, text, row + 1, gap});
        gap = false;
    }
    series.total = static_cast<int>(points.size());
    series.points = sample(points, cancel);
    return series;
}

}  // namespace je
