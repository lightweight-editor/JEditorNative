#pragma once

#include <QString>
#include <optional>

namespace je {

struct HtmlExpansion {
    QString text;
    int caret = 0;
};

/// 僅展開整行縮寫，保留行首空白 / Expand only standalone abbreviations, preserving indentation.
std::optional<HtmlExpansion> expandHtmlLine(const QString& line, const QString& indentUnit);

}  // namespace je
