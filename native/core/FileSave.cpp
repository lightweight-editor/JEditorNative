#include "core/FileSave.h"

#include "core/Settings.h"
#include "core/TextEncodings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace je {

namespace {

constexpr qint64 kVerifyChunk = 64 * 1024;

bool matches(const QString& path, const FileRevision& expected, const std::atomic_bool& cancel) {
    const QFileInfo info(path);
    if (expected.size < 0) {
        return !info.exists();
    }
    if (!info.isFile() || info.size() != expected.size || info.lastModified() != expected.modified) {
        return false;
    }
    if (expected.digest.isEmpty()) {
        return true;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd() && !cancel) {
        const QByteArray bytes = file.read(kVerifyChunk);
        if (bytes.isEmpty()) {
            return false;
        }
        hash.addData(bytes);
    }
    return !cancel && file.error() == QFile::NoError && hash.result() == expected.digest;
}

}  // namespace

SaveCleanup saveCleanup(const QString& languageId, const EditorConfigRules& rules) {
    const std::unique_ptr<QSettings> settings = openSettings();
    TrailingSpaces spaces = trailingSpacesFromName(
        settings->value(QLatin1StringView(settings_keys::kEditorStripTrailingSpaces),
                        QLatin1StringView(settings_defaults::kStripTrailingSpaces)).toString());
    // Markdown 行尾雙空格表示換行，除非 .editorconfig 明確要求清除，否則保留。
    // Markdown uses two trailing spaces for line breaks. Keep them unless .editorconfig overrides this.
    if (languageId == QStringLiteral("markdown")) {
        spaces = TrailingSpaces::None;
    }
    if (rules.trimTrailingWhitespace) {
        spaces = *rules.trimTrailingWhitespace ? TrailingSpaces::All : TrailingSpaces::None;
    }
    const bool newline = settings->value(QLatin1StringView(settings_keys::kEditorEnsureFinalNewline),
                                         settings_defaults::kEnsureFinalNewline).toBool();
    return {spaces, rules.insertFinalNewline.value_or(newline)};
}

LargeFileImage writeFileSnapshot(const FileSave& request, const std::atomic_bool& cancel) {
    LargeFileImage result;
    if (cancel) {
        return result;
    }
    result.text = request.cleanup.spaces == TrailingSpaces::None && !request.cleanup.finalNewline
                      ? request.text
                      : cleanUpForSave(request.text, request.cleanup.spaces, request.lines, request.caretLine,
                                       request.cleanup.finalNewline);
    result.encoding = request.encoding;
    result.separator = request.separator;
    QString converted = result.text;
    if (result.separator != QStringLiteral("\n")) {
        converted.replace(u'\n', result.separator);
    }
    const auto bytes = encodeText(converted, result.encoding);
    if (!bytes) {
        result.error = QCoreApplication::translate(
            "CodeEditor", "Some characters cannot be saved in %1; choose another encoding (File › Convert to Encoding)")
                           .arg(result.encoding);
        return result;
    }
    result.lineHashes = lineHashes(result.text);
    const auto digest = QCryptographicHash::hash(*bytes, QCryptographicHash::Sha256);
    QSaveFile file(request.path);
    if (!file.open(QIODevice::WriteOnly) || file.write(*bytes) != bytes->size()) {
        result.error = file.errorString();
        return result;
    }
    // 轉碼和暫存寫入期間也可能有人修改原檔。因此等到即將替換前才比對指紋。
    // Another program may edit during encoding or writing. Compare fingerprints immediately before replacement.
    if (!matches(request.path, request.expected, cancel) || cancel) {
        file.cancelWriting();
        result.error = QCoreApplication::translate("CodeEditor", "File changed on disk. Reload or save a copy before trying again.");
        return result;
    }
    if (!file.commit()) {
        result.error = file.errorString();
        return result;
    }
    result.diskBytes = *bytes;
    result.revision = {bytes->size(), QFileInfo(request.path).lastModified(), digest};
    return result;
}

}  // namespace je
