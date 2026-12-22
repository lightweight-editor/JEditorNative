#include "core/MinimapLayout.h"

#include <algorithm>
#include <cmath>

namespace je::minimap {

double pixelsPerLine(int lineCount, int height, int maxPixels) {
    if (lineCount <= 0 || height <= 0) {
        return maxPixels;
    }
    return std::min<double>(maxPixels, static_cast<double>(height) / lineCount);
}

int lineAt(int y, int lineCount, double pixelsPerLine) {
    if (lineCount <= 0 || pixelsPerLine <= 0) {
        return 0;
    }
    const int line = static_cast<int>(std::floor(std::max(0, y) / pixelsPerLine));
    return std::clamp(line, 0, lineCount - 1);
}

int topOf(int line, double pixelsPerLine) {
    return static_cast<int>(std::floor(line * pixelsPerLine));
}

Bar barFor(const QString& line, int tabWidth) {
    int column = 0;
    int start = -1;
    int end = 0;
    for (const QChar character : line) {
        const bool space = character.isSpace();
        if (start < 0 && !space) {
            start = column;
        }
        column += character == u'\t' ? std::max(1, tabWidth) : 1;
        if (!space) {
            end = column;
        }
    }
    return start < 0 ? Bar{} : Bar{start, end};
}

}  // namespace je::minimap
