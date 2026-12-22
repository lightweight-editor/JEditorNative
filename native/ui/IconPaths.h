#pragma once

#include "core/FileKinds.h"
#include "ui/Icons.h"

#include <QPainterPath>

namespace je {

/// 一個圖示的線條與實心部分（24×24 設計格）/ The strokes and filled parts of an icon on the 24×24 grid.
struct IconShape {
    QPainterPath strokes;
    QPainterPath fills;
};

/// 讀出圖示描述。語法接近 SVG 的 path，另加 O（圓：cx cy r）、R（圓角矩形：x y w h r）與
/// F／S（之後的部分改為實心／線條）。
/// Read an icon description. The syntax is close to SVG paths, plus O (circle: cx cy r), R (rounded
/// rectangle: x y w h r) and F / S (what follows is filled / stroked).
IconShape parseIconShape(const char* text);

/// 內建圖示的描述 / The description of a built-in icon.
const char* iconPath(IconId id);

/// 檔案圖示：線條圖示，或是彩色底上的一兩個字 / A file icon: a line icon, or one or two letters in colour.
struct FileGlyph {
    IconId icon;
    const char* letters;
    quint32 dark;   ///< 深色主題的顏色 / The colour in dark themes.
    quint32 light;  ///< 淺色主題的顏色 / The colour in light themes.
};

FileGlyph fileGlyph(FileKind kind);

}  // namespace je
