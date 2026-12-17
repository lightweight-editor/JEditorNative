#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <array>
#include <optional>

namespace je {

inline constexpr qint64 kMaxSchemeFileBytes = 2 * 1024 * 1024;
/// 沒有設定的顏色 / A colour that is not set.
inline constexpr quint32 kNoColor = 0xFFFFFFFFu;

/// 編輯器配色裡的非語法顏色 / The colours of an editor scheme other than syntax colours.
enum class SchemeColor : int {
    EditorBackground,
    EditorForeground,
    CurrentLine,
    Selection,
    LineNumber,
    LineNumberCurrent,
    GutterBackground,
    MatchingBracket,
    SearchHit,
    ErrorUnderline,
    WarningUnderline,
    InfoUnderline,
    Breakpoint,
    ExecutionLine,
    VcsAdded,
    VcsModified,
    VcsDeleted,
    ConsoleBackground,
    Count,
};

/// 語法類別的數量，順序與 syntax 層的 TokenStyle 相同（由那一層 static_assert 檢查）。
/// The number of syntax categories, in the same order as the syntax layer's TokenStyle (checked
/// there with a static_assert).
inline constexpr int kSchemeTokenCount = 17;

/// 一個語法類別的樣式；顏色為 0xRRGGBB / The style of one syntax category; colours are 0xRRGGBB.
struct SchemeToken {
    quint32 foreground = kNoColor;
    quint32 background = kNoColor;
    bool bold = false;
    bool italic = false;
    friend bool operator==(const SchemeToken&, const SchemeToken&) = default;
};

/// 編輯器配色，像 PyCharm 的 Editor › Color Scheme；只用 QtCore，所以顏色以整數保存。
/// An editor colour scheme, like PyCharm's Editor › Color Scheme. QtCore only, so colours are kept as
/// integers.
struct ColorScheme {
    friend bool operator==(const ColorScheme&, const ColorScheme&) = default;
    QString id;
    QString name;
    bool dark = true;
    /// 來源檔案，內建配色為空 / The file it came from; empty for built-in schemes.
    QString source;
    std::array<quint32, static_cast<std::size_t>(SchemeColor::Count)> colors{};
    std::array<SchemeToken, kSchemeTokenCount> tokens{};

    quint32 color(SchemeColor which) const { return colors[static_cast<std::size_t>(which)]; }
    void setColor(SchemeColor which, quint32 value) { colors[static_cast<std::size_t>(which)] = value; }
};

/// 語法類別在 JSON 配色裡的名稱，依 TokenStyle 的順序 / The syntax category names used in JSON schemes, in TokenStyle order.
const QStringList& schemeTokenNames();
/// SchemeColor 在 JSON 配色裡的名稱 / The SchemeColor names used in JSON schemes.
const QStringList& schemeColorNames();

/// 解析 #RRGGBB、RRGGBB，以及 JetBrains 省略前導零的寫法（"80" 即 000080）。
/// Parse #RRGGBB, RRGGBB and JetBrains' form without leading zeros ("80" is 000080).
quint32 parseHexColor(QStringView text);
QString hexColorName(quint32 color);

/// 內建配色（PyCharm 的 Islands Dark、Dark、Darcula、Light、IntelliJ Light、High Contrast，另加
/// Monokai、GitHub Light/Dark、Solarized Light）。
/// The built-in schemes: PyCharm's Islands Dark, Dark, Darcula, Light, IntelliJ Light and High
/// Contrast, plus Monokai, GitHub Light/Dark and Solarized Light.
const QList<ColorScheme>& builtinColorSchemes();

/// 依 id 或名稱（不分大小寫）找內建配色 / Find a built-in scheme by id or name, case-insensitively.
const ColorScheme* findBuiltinScheme(const QString& idOrName);

/// 解析 IntelliJ / PyCharm 的 .icls：沒寫到的顏色沿用 parent_scheme 對應的內建配色。
/// Parse an IntelliJ / PyCharm .icls file; whatever it leaves out comes from the built-in scheme
/// matching its parent_scheme.
std::optional<ColorScheme> parseIclsScheme(const QString& xml, QString* error);

/// 解析 JSON 配色（格式見 docs/color-schemes.md）/ Parse a JSON scheme (format in docs/color-schemes.md).
std::optional<ColorScheme> parseJsonScheme(const QByteArray& json, QString* error);

/// 依副檔名讀 .icls 或 .json 配色檔；id 由檔名而來 / Load a .icls or .json scheme file; the id comes from the file name.
std::optional<ColorScheme> parseSchemeFile(const QString& path, const QByteArray& bytes, QString* error);
std::optional<ColorScheme> loadColorSchemeFile(const QString& path, QString* error);

}  // namespace je
