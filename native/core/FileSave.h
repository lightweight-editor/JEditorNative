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
/// 經由 QSaveFile 寫入整個檔案；Windows 上目標被短暫鎖住時（防毒、索引、語言伺服器）會等一下再試。
/// 成功時回傳空字串，否則回傳錯誤。
/// Writes a whole file through QSaveFile, retrying briefly while Windows reports the target locked (antivirus,
/// indexers, language servers). Returns an empty string on success, otherwise the error.
QString writeFileReplacing(const QString& path, const QByteArray& bytes);

}  // namespace je
