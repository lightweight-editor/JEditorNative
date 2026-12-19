#include "core/JavaScriptDebug.h"

#include "core/LspTypes.h"
#include "core/Settings.h"

#include <QApplicationStatic>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>

#include <memory>

static void registerJavaScriptAdapter() {
    Q_INIT_RESOURCE(javascript);
}

namespace je {

namespace {

constexpr const char* kNodeSettingKey = settings_keys::kNodeExecutable;
constexpr qsizetype kHashPrefixLength = 16;
constexpr int kScriptAttempts = 2;

// 轉接器檔案放在本行程自己建立的暫存資料夾，隨 QApplication 一起刪除。
// The adapter file lives in a temporary folder this process created; it goes with QApplication.
struct AdapterScriptStore {
    QMutex mutex;
    std::unique_ptr<QTemporaryDir> directory;
};

Q_APPLICATION_STATIC(AdapterScriptStore, adapterScriptStore)

QByteArray adapterSource() {
    static const QByteArray source = [] {
        registerJavaScriptAdapter();
        QFile script(QStringLiteral(":/debugger/JavaScriptAdapter.cjs"));
        return script.open(QIODevice::ReadOnly) ? script.readAll() : QByteArray();
    }();
    return source;
}

bool isPlainEntry(const QFileInfo& info) {
    return !info.isSymLink() && !info.isJunction();
}

bool hasContent(const QString& path, const QByteArray& expected) {
    if (!isPlainEntry(QFileInfo(path))) {
        return false;
    }
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.size() == expected.size() && file.read(expected.size() + 1) == expected;
}

bool writeScript(const QString& path, const QByteArray& source) {
    const QFileInfo info(path);
    // 被換成連結或內容不符的舊檔先刪掉，QSaveFile 才不會寫到連結指向的地方。
    // Remove a stale file or a link first, so QSaveFile never writes through a link.
    if ((info.exists() || info.isSymLink()) && !QFile::remove(path)) {
        return false;
    }
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(source) == source.size() && file.commit();
}

bool isUsableDirectory(const QTemporaryDir& directory) {
    const QFileInfo info(directory.path());
    return directory.isValid() && info.isDir() && isPlainEntry(info);
}

QString stripQuotes(QString entry) {
    entry = entry.trimmed();
    if (entry.size() > 1 && entry.startsWith(u'"') && entry.endsWith(u'"')) {
        entry = entry.mid(1, entry.size() - 2);
    }
    return entry;
}

}  // namespace

bool isJavaScriptFile(const QString& path) {
    const auto suffix = QFileInfo(path).suffix().toLower();
    return suffix == "js" || suffix == "mjs" || suffix == "cjs";
}

bool isChromePageEndpoint(const QString& endpoint) {
    static const QRegularExpression pattern(
        QStringLiteral(R"(\Aws://127\.0\.0\.1:([1-9][0-9]{0,4})/devtools/page/[A-Za-z0-9_-]{1,128}\z)"));
    constexpr int kLastPort = 65535;
    const auto match = pattern.match(endpoint);
    return match.hasMatch() && match.capturedView(1).toInt() <= kLastPort;
}

QString nodeExecutableSetting() {
    return openSettings()->value(kNodeSettingKey).toString().trimmed();
}

void setNodeExecutableSetting(const QString& path) {
    const auto settings = openSettings();
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        settings->remove(kNodeSettingKey);
    } else {
        settings->setValue(kNodeSettingKey, trimmed);
    }
}

bool isUsableNodeExecutable(const QString& path) {
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isAbsolute() || !info.isFile() || !info.isExecutable()) {
        return false;
    }
#ifdef Q_OS_WIN
    return info.suffix().compare(QStringLiteral("exe"), Qt::CaseInsensitive) == 0;
#else
    return true;
#endif
}

QString findNodeOnPath(const QString& pathVariable, const QString& trustedRoot) {
#ifdef Q_OS_WIN
    const QString name = QStringLiteral("node.exe");
#else
    const QString name = QStringLiteral("node");
#endif
    const QString root = pathKey(trustedRoot);
    const QString prefix = root.endsWith(u'/') ? root : root + u'/';
    for (const QString& raw : pathVariable.split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
        const QString entry = stripQuotes(raw);
        if (entry.isEmpty() || !QDir::isAbsolutePath(entry)) {
            continue;
        }
        const QString key = pathKey(entry);
        if (!root.isEmpty() && (key == root || key.startsWith(prefix))) {
            continue;
        }
        const QString candidate = QDir::cleanPath(QDir(entry).filePath(name));
        if (isUsableNodeExecutable(candidate)) {
            return candidate;
        }
    }
    return {};
}

QString javaScriptAdapterScriptPath() {
    const QByteArray source = adapterSource();
    if (source.isEmpty()) {
        return {};
    }
    const auto digest = QCryptographicHash::hash(source, QCryptographicHash::Sha256).toHex().left(kHashPrefixLength);
    const QString name = QStringLiteral("JavaScriptAdapter-%1.cjs").arg(QString::fromLatin1(digest));
    auto* store = adapterScriptStore();
    const QMutexLocker lock(&store->mutex);
    for (int attempt = 0; attempt < kScriptAttempts; ++attempt) {
        if (!store->directory || !isUsableDirectory(*store->directory)) {
            if (store->directory) {
                // 資料夾被換掉時不能遞迴刪除它，那可能是指向別處的連結。
                // A replaced folder must not be removed recursively: it may be a link to elsewhere.
                store->directory->setAutoRemove(false);
            }
            store->directory = std::make_unique<QTemporaryDir>(QDir::temp().filePath(QStringLiteral("jeditor-js-XXXXXX")));
            if (!store->directory->isValid()) {
                return {};
            }
        }
        const QString path = store->directory->filePath(name);
        if (hasContent(path, source) || (writeScript(path, source) && hasContent(path, source))) {
            return path;
        }
        store->directory->setAutoRemove(isUsableDirectory(*store->directory));
        store->directory.reset();
    }
    return {};
}

JavaScriptAdapterLaunch prepareJavaScriptAdapter(const QString& configuredNode, const QString& trustedRoot,
                                                 const QString& pathVariable) {
    JavaScriptAdapterLaunch result;
    const QString configured = configuredNode.trimmed();
    result.node = configured.isEmpty() ? findNodeOnPath(pathVariable, trustedRoot) : configured;
    if (result.node.isEmpty()) {
        result.error = JavaScriptAdapterLaunch::Error::NodeMissing;
        return result;
    }
    if (!isUsableNodeExecutable(result.node)) {
        result.error = JavaScriptAdapterLaunch::Error::NodeInvalid;
        return result;
    }
    const QString script = javaScriptAdapterScriptPath();
    if (script.isEmpty()) {
        result.error = JavaScriptAdapterLaunch::Error::Script;
        return result;
    }
    // 命令列只有轉接器檔案的路徑（不受命令列長度限制），分頁位址和使用者參數一律經由 DAP 管道傳送。
    // Only the adapter file's path goes on the command line, whatever the script's size. Page endpoints
    // and user arguments travel over DAP.
    result.command = {result.node, QStringLiteral("--"), QDir::toNativeSeparators(script)};
    return result;
}

}  // namespace je
