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

// Windows 上的短暫讀取鎖（防毒、索引、語言伺服器）可能擋下取代檔案；只有失敗時才等，總共約一秒。
// A transient Windows sharing lock (antivirus, indexers, language servers) can block replacing the file; the
// waits, about a second in all, happen only after a failure.
#ifdef Q_OS_WIN
constexpr unsigned long kReplaceDelays[] = {0, 15, 40, 90, 160, 300, 500};
#else
constexpr unsigned long kReplaceDelays[] = {0};
#endif

bool retryableReplace(QFileDevice::FileError error) {
    return error == QFileDevice::RenameError || error == QFileDevice::PermissionsError || error == QFileDevice::OpenError;
}

QString commitSnapshot(const FileSave& request, const QByteArray& bytes, const std::atomic_bool& cancel) {
    // 每次重試都先驗證原檔 / Revalidate the target on every attempt.
    QString failure;
    for (const auto delay : kReplaceDelays) {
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

std::optional<QByteArray> replacedContent(const QString& path, const QByteArray& digest) {
    QFile file(path);
    if (!file.exists()) {
        return QByteArray("");
    }
    if (digest.isEmpty() || file.size() > kMaxOwnBytes || !file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QByteArray bytes = file.readAll();
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) == digest ? std::optional(bytes) : std::nullopt;
}

QString writeFileReplacing(const QString& path, const QByteArray& bytes) {
    QString failure;
    for (const auto delay : kReplaceDelays) {
        if (delay) {
            QThread::msleep(delay);
        }
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit()) {
            return {};
        }
        failure = file.errorString();
        if (!retryableReplace(file.error())) {
            break;
        }
    }
    return failure;
}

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
    result.replaced = replacedContent(request.path, request.expected.digest);
    result.error = commitSnapshot(request, *bytes, cancel);
    if (!result.error.isEmpty()) {
        return result;
    }
    result.diskBytes = *bytes;
    result.revision = {bytes->size(), QFileInfo(request.path).lastModified(), digest};
    return result;
}

}  // namespace je
