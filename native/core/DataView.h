#pragma once

#include "core/ConsoleVariables.h"

#include <QByteArray>
#include <QChar>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// 資料檢視（PyCharm 的 View as DataFrame / View as Array）的一欄：名稱、dtype 與數值欄的範圍。
/// One column of the Data View (PyCharm's View as DataFrame / View as Array): name, dtype and, for a
/// numeric column, its range.
struct DataColumn {
    QString name;
    QString dtype;
    /// numpy 的種類字母：i、u、f 是數值，b、O、M、U… 不是 / numpy's kind letter: i, u and f are numeric.
    QChar kind = u'O';
    bool hasRange = false;
    double minimum = 0.0;
    double maximum = 0.0;
    bool isNumeric() const { return kind == u'i' || kind == u'u' || kind == u'f'; }
};

/// 一格：有限的數字，或橋接已經轉好的文字 / One cell: a finite number, or text the bridge already made.
struct DataCell {
    QString text;
    double number = 0.0;
    bool isNumber = false;
};

/// 要哪一塊資料 / Which block of data to fetch.
struct DataRequest {
    qint64 rowStart = 0;
    qint64 rowCount = 0;
    qint64 columnStart = 0;
    qint64 columnCount = 0;
    /// 超過二維的陣列，前面各維的索引 / For an array above two dimensions, the index of each leading one.
    QList<qint64> slice;
    /// 要不要欄位標題（第一次載入時）/ Whether to include the column headers (on the first load).
    bool header = false;
    /// 回覆的字數上限；0 用橋接的預設 / The answer's size limit in characters; 0 keeps the bridge's default.
    qint64 maxChars = 0;
    bool operator==(const DataRequest&) const = default;
};

/// 橋接回覆的一個資料視窗 / One window of data answered by the bridge.
struct DataWindow {
    /// 通道要求的編號；除錯器的回覆沒有編號 / The channel request id; debugger answers have none.
    qint64 id = -1;
    /// DataFrame、Series、ndarray、list 或 polars / DataFrame, Series, ndarray, list or polars.
    QString kind;
    QString type;
    /// 二維檢視的總列數與總欄數 / Total rows and columns of the two-dimensional view.
    qint64 rowCount = 0;
    qint64 columnCount = 0;
    /// 原本的形狀（可能超過二維）與實際用到的切片 / The original shape (maybe above two dimensions) and the slice used.
    QList<qint64> dimensions;
    QList<qint64> slice;
    qint64 rowStart = 0;
    qint64 columnStart = 0;
    bool hasColumns = false;
    QList<DataColumn> columns;
    QStringList index;
    QList<QList<DataCell>> rows;
    QString error;
};

/// 浮點數的顯示格式，像 Python 的 %.3f；只接受 %[.精度](f|e|g|d) 加前後的文字，不交給 printf。
/// A float display format like Python's %.3f. Only %[.precision](f|e|g|d) with literal text around it is
/// accepted, and it never reaches printf.
struct NumberFormat {
    QString prefix;
    QString suffix;
    char type = 'f';
    int precision = -1;
};

namespace data_view {
/// 每次多要的列數，和 PyCharm 一樣一頁 100 列 / Rows fetched per page, 100 as in PyCharm.
inline constexpr qint64 kPageRows = 100;
/// 主控台一次顯示的欄數；除錯器的結果字串有長度上限，所以欄更少、字數也有上限。
/// Columns shown at once from the console; a debugger result string has a length limit, so it gets fewer
/// columns and a character budget.
inline constexpr qint64 kConsoleColumns = 200;
inline constexpr qint64 kDebuggerColumns = 50;
inline constexpr qint64 kDebuggerChars = 30000;
inline constexpr char kAnswerPrefix[] = "data-";
}  // namespace data_view

/// 解析橋接的回覆；格式不對時回傳 nullopt。橋接回報的錯誤放在 error 裡。字串、列數與欄數都有上限。
/// Parse an answer from the bridge, nullopt when malformed. An error reported by the bridge goes in error.
/// Strings, rows and columns are all capped.
std::optional<DataWindow> parseDataWindow(const QByteArray& json);

/// 要求的 JSON 內容（不含路徑）/ The request as JSON, without a path.
QJsonObject dataRequestObject(const DataRequest& request);
/// 主控台通道的資料要求檔內容 / The contents of a data request file on the console channel.
QByteArray consoleDataRequest(qint64 id, const ConsoleVariablePath& path, const DataRequest& request);
/// 讀出並刪掉通道資料夾裡所有的資料回覆；會碰磁碟，只能在工作執行緒呼叫。
/// Read and delete every data answer in the channel folder; it touches the disk, so call it on a worker only.
QList<DataWindow> readDataAnswers(const QString& folder);

/// 在除錯中的框架裡求值的運算式：把內嵌的橋接放進一個新的字典執行後呼叫它，不留下任何模組或名稱。
/// target 是除錯器給的 evaluateName。
/// The expression evaluated in the debugged frame: the embedded bridge runs in a fresh dictionary and is
/// called there, leaving no module or name behind. target is the debugger's evaluateName.
QString debuggerDataExpression(const QString& target, const DataRequest& request);
/// Python 的字串字面值（單引號，非 ASCII 用跳脫）/ A Python string literal (single quotes, non-ASCII escaped).
QString pythonStringLiteral(const QString& text);
/// 除錯器 evaluate 的結果（data_window_json 回傳字串的 repr）轉成資料視窗；看不懂時回傳 nullopt。
/// Turn a debugger evaluate result (the repr of the string data_window_json returned) into a data window,
/// nullopt when it cannot be read.
std::optional<DataWindow> parseDebuggerDataResult(const QString& result);
/// 只帶錯誤訊息的視窗 / A window that carries only an error message.
DataWindow dataErrorWindow(const QString& message);
/// 還原除錯器回傳的 repr(str)；不是單純的字串字面值時回傳 nullopt。
/// Undo the repr(str) a debugger returns; nullopt when it is not a plain string literal.
std::optional<QString> parsePythonStringLiteral(const QString& literal);

/// 能不能用資料檢視開啟：pandas、numpy、polars 的表格與陣列，以及元素是串列或元組的串列（看值的預覽）。
/// Whether a value can open in the Data View: pandas, numpy and polars tables and arrays, and lists whose
/// elements are lists or tuples (judged by the value preview).
bool isDataViewType(const QString& typeName, const QString& valuePreview);
/// 用「View as DataFrame」還是「View as Array」/ Whether the action reads View as DataFrame or View as Array.
bool isDataFrameType(const QString& typeName);

/// 空字串或不合格式時回傳 nullopt / nullopt for an empty or invalid format.
std::optional<NumberFormat> parseNumberFormat(const QString& text);
/// 一格要顯示的文字：浮點數欄套用格式，整數不帶小數點，其他是橋接給的文字。
/// The text shown for a cell: float columns use the format, integers have no decimal point and anything
/// else is the bridge's text.
QString formatDataCell(const DataCell& cell, const DataColumn& column, const std::optional<NumberFormat>& format);
/// 熱度圖的位置 0..1；不是數值格或欄沒有範圍時回傳 -1 / The heat map position 0..1, -1 when not applicable.
double heatFraction(const DataCell& cell, const DataColumn& column);

}  // namespace je
