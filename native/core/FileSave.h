#pragma once

#include "core/EditorConfig.h"
#include "core/LargeFile.h"
#include "core/OwnEdits.h"
#include "core/ProjectLifecycle.h"

#include <optional>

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
/// 存檔會換掉的內容：檔案還是 digest 那一份才回傳，不存在時是空的。別人剛改過、太大或不知道原本是什麼時沒有值。
/// What a save is about to replace, if the file still is the one with that digest; empty when there is no file. Nothing when somebody
/// else just changed it, when it is too large, or when its content is not known.
std::optional<QByteArray> replacedContent(const QString& path, const QByteArray& digest);
/// 經由 QSaveFile 寫入整個檔案；Windows 上目標被短暫鎖住時（防毒、索引、語言伺服器）會等一下再試。
/// 成功時回傳空字串，否則回傳錯誤。
/// Writes a whole file through QSaveFile, retrying briefly while Windows reports the target locked (antivirus,
/// indexers, language servers). Returns an empty string on success, otherwise the error.
QString writeFileReplacing(const QString& path, const QByteArray& bytes);

}  // namespace je
