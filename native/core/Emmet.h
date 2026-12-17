#pragma once

#include <QString>
#include <optional>

namespace je {

inline constexpr int kEmmetMaxLine = 256;
inline constexpr int kEmmetMaxOutput = 32768;

struct EmmetExpansion {
    QString text;
    int caret = 0;
};

/// 僅展開整行縮寫，保留行首空白 / Expand only standalone abbreviations, preserving indentation.
std::optional<EmmetExpansion> expandHtmlLine(const QString& line, const QString& indentUnit);
std::optional<EmmetExpansion> expandCssLine(const QString& line);

}  // namespace je
