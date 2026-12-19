#pragma once

#include "core/VtScreen.h"

#include <memory>
#include <vector>

namespace je {

using SharedTermLine = std::shared_ptr<const TermLine>;

/// 重新排行時要跟著走的游標：line 是行清單裡的索引，wrapPending 表示停在行尾等下一個字換行。
/// The cursor that reflow carries along: line indexes the line list; wrapPending means it waits at the
/// end of a line for the next character to wrap.
struct ReflowCursor {
    int line = 0;
    int column = 0;
    bool wrapPending = false;
};

/// 把自動換行的行接回原本的一行，再依新寬度重新換行；寬字元不拆開。
/// 游標停在同一個字元上；不必改動的行直接共用，時間與總格數成正比。
/// Join soft-wrapped lines into their logical lines and wrap them again at the new width, keeping wide
/// characters whole. The cursor stays on the same character. Lines that need no change are shared, so
/// the work is proportional to the cells that move.
std::vector<SharedTermLine> reflowTerminalLines(const std::vector<SharedTermLine>& lines, int columns,
                                                ReflowCursor& cursor);

}  // namespace je
