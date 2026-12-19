#include "core/MicroPython.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace je {

namespace {

constexpr int kMaxDevices = 256;
constexpr int kMaxEntries = 10000;
constexpr qsizetype kMaxPortChars = 256;
constexpr qsizetype kMaxRemoteChars = 512;
constexpr int kMaxFolderDepth = 16;
constexpr int kHexBase = 16;
constexpr int kUsbIdDigits = 4;
constexpr qsizetype kUsbIdField = 2;
constexpr qsizetype kFirstDescriptionField = 3;
constexpr qsizetype kTwoWords = 2;
// 每個參數在命令列上多出的引號與空白 / The quotes and the space each argument adds to a command line.
constexpr qsizetype kArgumentOverhead = 3;
constexpr char kNone[] = "None";
constexpr char16_t kRemotePrefix = u':';
// Raspberry Pi（RP2040、RP2350）、Espressif（ESP32-S2/S3/C3 的內建 USB）、MicroPython 官方的 VID，
// 以及 ESP32 等板子常用的 USB 序列晶片：Silicon Labs CP210x、WCH CH340、FTDI。
// Raspberry Pi (RP2040, RP2350), Espressif (the built-in USB of ESP32-S2/S3/C3), MicroPython's own VID, and the
// USB-serial bridges common on ESP32 and other boards: Silicon Labs CP210x, WCH CH340 and FTDI.
constexpr quint16 kBoardVendors[] = {0x2E8A, 0x303A, 0xF055, 0x10C4, 0x1A86, 0x0403};
// pyserial 回報的製造商名稱裡有空白的常見例子 / Common manufacturer names with a space, as pyserial reports them.
constexpr const char* kTwoWordMakers[] = {"Raspberry Pi", "Silicon Labs"};
// 不上傳到板子的資料夾：快取、虛擬環境與建置輸出 / Folders never uploaded: caches, virtual environments and build output.
constexpr const char* kSkippedFolders[] = {"__pycache__", "venv", "env", "node_modules", "build", "dist", "site-packages"};
constexpr char kVenvMarker[] = "pyvenv.cfg";

QString noneToEmpty(const QString& value) {
    return value == QLatin1String(kNone) ? QString() : value;
}

bool hasControlCharacter(const QString& text) {
    return std::any_of(text.begin(), text.end(), [](QChar c) {
        return c.category() == QChar::Other_Control || c == QChar::LineSeparator || c == QChar::ParagraphSeparator;
    });
}

bool validLocalPath(const QString& local) {
    return !local.isEmpty() && QDir::isAbsolutePath(local) && !local.startsWith(u'-') && !local.startsWith(kRemotePrefix)
           && !hasControlCharacter(local);
}

QString remoteArgument(const QString& path) {
    return QChar(kRemotePrefix) + path;
}

// pyserial 的製造商與產品之間只有空白；"None" 表示沒有，常見的兩個字的製造商另外認
// pyserial separates manufacturer and product by a space only; "None" means absent, and common two-word
// manufacturers are recognised.
void describe(MicroPythonDevice& device, QStringList words) {
    if (!words.isEmpty() && words.last() == QLatin1String(kNone)) {
        words.removeLast();
        device.manufacturer = noneToEmpty(words.join(u' '));
        return;
    }
    if (!words.isEmpty() && words.first() == QLatin1String(kNone)) {
        words.removeFirst();
        device.product = words.join(u' ');
        return;
    }
    qsizetype makerWords = words.isEmpty() ? 0 : 1;
    const QString text = words.join(u' ');
    for (const char* maker : kTwoWordMakers) {
        if (text.startsWith(QString::fromLatin1(maker) + u' ')) {
            makerWords = kTwoWords;
        }
    }
    device.manufacturer = words.mid(0, makerWords).join(u' ');
    device.product = words.mid(makerWords).join(u' ');
}

std::optional<MicroPythonDevice> parseDeviceLine(const QString& line) {
    static const QRegularExpression usbId(QStringLiteral("^([0-9A-Fa-f]{4}):([0-9A-Fa-f]{4})$"));
    const QStringList words = line.split(u' ', Qt::SkipEmptyParts);
    if (words.size() <= kUsbIdField || !validMicroPythonPort(words.first())) {
        return std::nullopt;
    }
    const QRegularExpressionMatch match = usbId.match(words.at(kUsbIdField));
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    MicroPythonDevice device;
    device.port = words.first();
    device.serialNumber = noneToEmpty(words.at(1));
    device.vendorId = match.captured(1).toUShort(nullptr, kHexBase);
    device.productId = match.captured(2).toUShort(nullptr, kHexBase);
    describe(device, words.mid(kFirstDescriptionField));
    device.likelyBoard = likelyMicroPythonVendor(device.vendorId)
                         || device.manufacturer.contains(QLatin1String("MicroPython"), Qt::CaseInsensitive);
    return device;
}

bool skippedFolder(const QFileInfo& info) {
    const QString name = info.fileName();
    if (name.startsWith(u'.') || QFileInfo::exists(QDir(info.absoluteFilePath()).filePath(QLatin1String(kVenvMarker)))) {
        return true;
    }
    return std::any_of(std::begin(kSkippedFolders), std::end(kSkippedFolders),
                       [&name](const char* skipped) { return name == QLatin1String(skipped); });
}

struct Folder {
    QString path;
    int depth = 0;
};

// 一個資料夾的 .py 檔加進結果，子資料夾排進待辦；到上限就標記 truncated 並停止
// Adds one folder's .py files to the result and queues its subfolders; at a limit it marks truncated and stops.
void collectFolder(const QDir& base, const Folder& folder, int maxFiles, qint64 maxBytes, MicroPythonProjectFiles& result,
                   QList<Folder>& pending) {
    const QFileInfoList entries = QDir(folder.path).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                                                                  QDir::Name | QDir::IgnoreCase | QDir::DirsLast);
    for (const QFileInfo& info : entries) {
        if (info.isDir()) {
            if (folder.depth + 1 < kMaxFolderDepth && !skippedFolder(info)) {
                pending.append({info.absoluteFilePath(), folder.depth + 1});
            }
            continue;
        }
        if (info.suffix().compare(QLatin1String("py"), Qt::CaseInsensitive) != 0) {
            continue;
        }
        const std::optional<QString> remote = normalizedRemotePath(base.relativeFilePath(info.absoluteFilePath()));
        if (!remote || remote->isEmpty()) {
            continue;
        }
        if (result.files.size() >= maxFiles || result.bytes + info.size() > maxBytes) {
            result.truncated = true;
            return;
        }
        result.files.append({info.absoluteFilePath(), *remote});
        result.bytes += info.size();
    }
}

qsizetype commandChars(const QStringList& arguments) {
    qsizetype total = 0;
    for (const QString& argument : arguments) {
        total += argument.size() + kArgumentOverhead;
    }
    return total;
}

}  // namespace

QString MicroPythonDevice::label() const {
    QStringList parts;
    for (const QString& part : {manufacturer, product}) {
        if (!part.isEmpty()) {
            parts.append(part);
        }
    }
    QString description = parts.join(u' ');
    if (description.isEmpty() && vendorId != 0) {
        description = QStringLiteral("%1:%2")
                          .arg(QString::number(vendorId, kHexBase).rightJustified(kUsbIdDigits, u'0'),
                               QString::number(productId, kHexBase).rightJustified(kUsbIdDigits, u'0'))
                          .toUpper();
    }
    return description.isEmpty() ? port : QStringLiteral("%1 (%2)").arg(port, description);
}

bool likelyMicroPythonVendor(quint16 vendorId) {
    return std::find(std::begin(kBoardVendors), std::end(kBoardVendors), vendorId) != std::end(kBoardVendors);
}

QList<MicroPythonDevice> parseMicroPythonDevices(const QString& output) {
    QList<MicroPythonDevice> devices;
    for (const QString& line : output.split(u'\n')) {
        if (devices.size() >= kMaxDevices) {
            break;
        }
        if (std::optional<MicroPythonDevice> device = parseDeviceLine(line.trimmed())) {
            devices.append(*device);
        }
    }
    std::stable_sort(devices.begin(), devices.end(),
                     [](const MicroPythonDevice& a, const MicroPythonDevice& b) { return a.likelyBoard && !b.likelyBoard; });
    return devices;
}

QList<MicroPythonEntry> parseMicroPythonListing(const QString& output) {
    // mpremote 印 "{大小:12} {名稱}{/}"；其他列（例如開頭的 "ls :"）略過
    // mpremote prints "{size:12} {name}{/}"; any other line, such as the leading "ls :", is skipped.
    static const QRegularExpression row(QStringLiteral("^\\s*(\\d+) (.+)$"));
    QList<MicroPythonEntry> entries;
    for (QString line : output.split(u'\n')) {
        line.remove(u'\r');
        const QRegularExpressionMatch match = row.match(line);
        if (!match.hasMatch() || entries.size() >= kMaxEntries) {
            continue;
        }
        MicroPythonEntry entry;
        entry.name = match.captured(2);
        entry.directory = entry.name.endsWith(u'/');
        if (entry.directory) {
            entry.name.chop(1);
        }
        if (entry.name.isEmpty() || entry.name == QLatin1String(".") || entry.name == QLatin1String("..") || entry.name.contains(u'/')) {
            continue;
        }
        entry.size = match.captured(1).toLongLong();
        entries.append(entry);
    }
    std::stable_sort(entries.begin(), entries.end(), [](const MicroPythonEntry& a, const MicroPythonEntry& b) {
        if (a.directory != b.directory) {
            return a.directory;
        }
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return entries;
}

bool validMicroPythonPort(const QString& port) {
    if (port.isEmpty() || port.size() > kMaxPortChars || port.startsWith(u'-') || port == QLatin1String("+")
        || port == QLatin1String("list") || hasControlCharacter(port)) {
        return false;
    }
    return std::none_of(port.begin(), port.end(), [](QChar c) { return c.isSpace(); });
}

std::optional<QString> normalizedRemotePath(const QString& path) {
    if (path.size() > kMaxRemoteChars || hasControlCharacter(path) || path.startsWith(u'-') || path.startsWith(u'/')) {
        return std::nullopt;
    }
    // 引號與反斜線會進到建立資料夾的程式碼裡，一律不收 / Quotes and backslashes would reach the folder-making code, so none are accepted.
    if (path.contains(u'\\') || path.contains(u'\'') || path.contains(u'"')) {
        return std::nullopt;
    }
    QStringList parts;
    for (const QString& part : path.split(u'/', Qt::SkipEmptyParts)) {
        if (part == QLatin1String(".") || part == QLatin1String("..")) {
            return std::nullopt;
        }
        parts.append(part);
    }
    return parts.join(u'/');
}

QString joinRemotePath(const QString& directory, const QString& name) {
    return directory.isEmpty() ? name : directory + u'/' + name;
}

QStringList mpremoteDevicesArguments() {
    return {QStringLiteral("connect"), QStringLiteral("list")};
}

QStringList mpremoteArguments(const QString& port, const QStringList& command) {
    if (!validMicroPythonPort(port)) {
        return {};
    }
    return QStringList{QStringLiteral("connect"), port} + command;
}

QStringList mpremoteListArguments(const QString& port, const QString& directory) {
    const std::optional<QString> path = normalizedRemotePath(directory);
    if (!path) {
        return {};
    }
    return mpremoteArguments(port, {QStringLiteral("fs"), QStringLiteral("ls"), remoteArgument(*path)});
}

QStringList mpremoteUploadArguments(const QString& port, const QString& local, const QString& remote) {
    const std::optional<QString> path = normalizedRemotePath(remote);
    if (!path || path->isEmpty() || !validLocalPath(local)) {
        return {};
    }
    return mpremoteArguments(port, {QStringLiteral("fs"), QStringLiteral("cp"), local, remoteArgument(*path)});
}

QStringList mpremoteDownloadArguments(const QString& port, const QString& remote, const QString& local) {
    const std::optional<QString> path = normalizedRemotePath(remote);
    if (!path || path->isEmpty() || !validLocalPath(local)) {
        return {};
    }
    return mpremoteArguments(port, {QStringLiteral("fs"), QStringLiteral("cp"), remoteArgument(*path), local});
}

QStringList mpremoteRemoveArguments(const QString& port, const QString& remote, bool directory) {
    const std::optional<QString> path = normalizedRemotePath(remote);
    if (!path || path->isEmpty()) {
        return {};
    }
    const QString command = directory ? QStringLiteral("rmdir") : QStringLiteral("rm");
    return mpremoteArguments(port, {QStringLiteral("fs"), command, remoteArgument(*path)});
}

QStringList mpremoteMakeDirectoryArguments(const QString& port, const QString& remote) {
    const std::optional<QString> path = normalizedRemotePath(remote);
    if (!path || path->isEmpty()) {
        return {};
    }
    return mpremoteArguments(port, {QStringLiteral("fs"), QStringLiteral("mkdir"), remoteArgument(*path)});
}

QStringList mpremoteRunArguments(const QString& port, const QString& local) {
    if (!validLocalPath(local)) {
        return {};
    }
    return mpremoteArguments(port, {QStringLiteral("run"), local});
}

QStringList mpremoteResetArguments(const QString& port, bool soft) {
    return mpremoteArguments(port, {soft ? QStringLiteral("soft-reset") : QStringLiteral("reset")});
}

QStringList mpremoteReplArguments(const QString& port) {
    return mpremoteArguments(port, {QStringLiteral("repl")});
}

QStringList remoteParentDirectories(const QList<MicroPythonUpload>& uploads) {
    QSet<QString> folders;
    for (const MicroPythonUpload& upload : uploads) {
        const std::optional<QString> path = normalizedRemotePath(upload.remote);
        if (!path) {
            continue;
        }
        const QStringList parts = path->split(u'/');
        for (qsizetype count = 1; count < parts.size(); ++count) {
            folders.insert(parts.mid(0, count).join(u'/'));
        }
    }
    // 字典順序讓父資料夾一定排在子資料夾前面 / Lexical order always puts a parent before its children.
    QStringList sorted(folders.begin(), folders.end());
    std::sort(sorted.begin(), sorted.end());
    return sorted;
}

QString makeDirectoriesCode(const QStringList& directories) {
    QStringList quoted;
    for (const QString& directory : directories) {
        quoted.append(QStringLiteral("'%1'").arg(directory));
    }
    return QStringLiteral("import os\nfor d in [%1]:\n try:\n  os.mkdir(d)\n except OSError:\n  pass\n").arg(quoted.join(u','));
}

QList<QStringList> mpremoteUploadBatches(const QString& port, const QList<MicroPythonUpload>& uploads, qsizetype maxChars) {
    if (!validMicroPythonPort(port) || uploads.isEmpty()) {
        return {};
    }
    const QStringList header{QStringLiteral("connect"), port};
    QList<QStringList> copies;
    for (const MicroPythonUpload& upload : uploads) {
        const QStringList arguments = mpremoteUploadArguments(port, upload.local, upload.remote);
        if (arguments.isEmpty()) {
            return {};
        }
        copies.append(arguments.mid(header.size()));
    }
    QList<QStringList> batches;
    QStringList current = header;
    if (const QStringList folders = remoteParentDirectories(uploads); !folders.isEmpty()) {
        current << QStringLiteral("exec") << makeDirectoriesCode(folders);
    }
    for (const QStringList& copy : std::as_const(copies)) {
        const bool started = current.size() > header.size();
        if (started && commandChars(current) + commandChars(copy) + kArgumentOverhead > maxChars) {
            batches.append(current);
            current = header;
        }
        if (current.size() > header.size()) {
            current << QStringLiteral("+");
        }
        current << copy;
    }
    batches.append(current);
    return batches;
}

MicroPythonProjectFiles collectMicroPythonFiles(const QString& root, int maxFiles, qint64 maxBytes) {
    MicroPythonProjectFiles result;
    const QDir base(root);
    if (root.isEmpty() || !base.exists()) {
        return result;
    }
    QList<Folder> pending{{base.absolutePath(), 0}};
    while (!pending.isEmpty() && !result.truncated) {
        collectFolder(base, pending.takeFirst(), maxFiles, maxBytes, result, pending);
    }
    return result;
}

}  // namespace je
