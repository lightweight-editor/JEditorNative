#pragma once

#include "core/EditorConfig.h"
#include "core/LargeFile.h"
#include "core/ProjectLifecycle.h"

namespace je {

struct SaveCleanup {
    TrailingSpaces spaces = TrailingSpaces::None;
    bool finalNewline = false;
};

SaveCleanup saveCleanup(const QString& languageId, const EditorConfigRules& rules);

/// 存檔不鎖住編輯器。背景工作只寫使用者觸發存檔時的版本。
/// The editor stays usable. A save writes only the snapshot captured when the user requested it.
struct FileSave {
    QString path;
    QString text;
    QString encoding;
    QString separator;
    FileRevision expected;
    SaveCleanup cleanup;
    QSet<size_t> lines;
    int caretLine = 0;
};

LargeFileImage writeFileSnapshot(const FileSave& request, const std::atomic_bool& cancel);

}  // namespace je
