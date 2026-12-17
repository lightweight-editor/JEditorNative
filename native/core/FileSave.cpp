#include "core/FileSave.h"

#include "core/Settings.h"
#include "core/TextEncodings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QThread>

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

QString saveCancelled() {
    return QCoreApplication::translate("CodeEditor", "Save cancelled.");
}

QString commitSnapshot(const FileSave& request, const QByteArray& bytes, const std::atomic_bool& cancel) {
#ifdef Q_OS_WIN
    // Windows 上的短暫讀取鎖可能擋下重新命名。每次重試都先驗證原檔。
    // A transient Windows sharing lock can block replacement. Revalidate the target on every attempt.
    constexpr unsigned long delays[] = {0, 15, 40, 90, 160};
#else
    constexpr unsigned long delays[] = {0};
#endif
    QString failure;
    for (const auto delay : delays) {
        if (delay && !cancel) {
            QThread::msleep(delay);
        }
        if (cancel) {
            return saveCancelled();
        }
        QSaveFile file(request.path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
            return file.errorString();
        }
        if (!matches(request.path, request.expected, cancel) || cancel) {
            file.cancelWriting();
            return cancel ? saveCancelled() : QCoreApplication::translate(
                "CodeEditor", "File changed on disk. Reload or save a copy before trying again.");
        }
        if (file.commit()) {
            return {};
        }
        failure = file.errorString();
        if (file.error() != QFileDevice::RenameError && file.error() != QFileDevice::PermissionsError) {
            break;
        }
    }
    return failure;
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
        result.error = saveCancelled();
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
    result.change = replacementRange(request.text, result.text);
    result.editCost = documentCost(result.text.size(), result.text.count(u'\n') + 1, bytes->size());
    result.lineHashes = lineHashes(result.text);
    const auto digest = QCryptographicHash::hash(*bytes, QCryptographicHash::Sha256);
    result.error = commitSnapshot(request, *bytes, cancel);
    if (!result.error.isEmpty()) {
        return result;
    }
    result.diskBytes = *bytes;
    result.revision = {bytes->size(), QFileInfo(request.path).lastModified(), digest};
    return result;
}

}  // namespace je
