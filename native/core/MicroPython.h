#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <optional>

namespace je {

/// mpremote 的「自動找第一個 USB 序列埠」/ mpremote's "first USB serial port it finds".
inline constexpr char kMicroPythonAutoPort[] = "auto";
/// 上傳專案的上限：MicroPython 板子的快閃記憶體通常只有 1–16 MB。
/// The limits of Upload Project: a MicroPython board usually has only 1–16 MB of flash.
inline constexpr int kMaxMicroPythonUploadFiles = 200;
inline constexpr qint64 kMaxMicroPythonUploadBytes = 4 * 1024 * 1024;
/// Windows 的命令列最長約 32767 字元；每個 mpremote 程序的參數留在這以下。
/// A Windows command line holds about 32767 characters; each mpremote process stays well below it.
inline constexpr qsizetype kMaxMpremoteCommandChars = 24000;

/// `mpremote connect list` 的一列：序列埠與 USB 資訊。
/// One line of `mpremote connect list`: a serial port and its USB details.
struct MicroPythonDevice {
    QString port;
    QString serialNumber;
    quint16 vendorId = 0;
    quint16 productId = 0;
    QString manufacturer;
    QString product;
    /// USB 廠商看起來是 MicroPython 開發板（Raspberry Pi、Espressif、常見的 USB 序列晶片）
    /// The USB vendor looks like a MicroPython board (Raspberry Pi, Espressif, common USB-serial bridges).
    bool likelyBoard = false;
    /// 下拉選單顯示的文字 / The text shown in the device list.
    QString label() const;
};

/// `mpremote fs ls` 的一筆：名稱、大小與是否為資料夾。
/// One entry of `mpremote fs ls`: name, size and whether it is a folder.
struct MicroPythonEntry {
    QString name;
    qint64 size = 0;
    bool directory = false;
};

/// 要上傳的一個檔案：本機絕對路徑與板子上的相對路徑 / One file to upload: an absolute local path and a
/// path on the board relative to its working folder.
struct MicroPythonUpload {
    QString local;
    QString remote;
};

/// 專案裡要上傳的 .py 檔；超過上限時 truncated 為 true / The project's .py files to upload; truncated
/// is true when a limit cut the list short.
struct MicroPythonProjectFiles {
    QList<MicroPythonUpload> files;
    qint64 bytes = 0;
    bool truncated = false;
};

/// 常見 MicroPython 開發板或其 USB 序列晶片的廠商 ID / A vendor ID of a common MicroPython board or of
/// its USB-serial bridge.
bool likelyMicroPythonVendor(quint16 vendorId);
/// 解析 `mpremote connect list` 的輸出，可能的開發板排在前面；看不懂的列略過。
/// Parses `mpremote connect list`, likely boards first; lines it cannot read are skipped.
QList<MicroPythonDevice> parseMicroPythonDevices(const QString& output);
/// 解析 `mpremote fs ls` 的輸出（「大小 名稱」，資料夾以 / 結尾），資料夾在前。
/// Parses `mpremote fs ls` ("size name", folders ending in /), folders first.
QList<MicroPythonEntry> parseMicroPythonListing(const QString& output);

/// 可交給 `mpremote connect` 的裝置名稱：不是選項、沒有空白或控制字元。
/// A device name `mpremote connect` may receive: not an option, no spaces or control characters.
bool validMicroPythonPort(const QString& port);
/// 板子上相對於 ':' 的路徑，正規化後回傳（空字串是根目錄）；含換行、引號、反斜線、`..`、開頭的 '-' 或 '/'
/// 時回傳 nullopt。
/// A path on the board relative to ':', normalised (empty is the root); nullopt when it holds a
/// newline, a quote, a backslash, `..`, or starts with '-' or '/'.
std::optional<QString> normalizedRemotePath(const QString& path);
/// 資料夾與名稱接成板子上的路徑 / A folder and a name joined into a path on the board.
QString joinRemotePath(const QString& directory, const QString& name);

/// `connect list` / `connect list`.
QStringList mpremoteDevicesArguments();
/// `connect <port> <command…>`；裝置名稱不合法時回傳空清單（以下各函式皆同）。
/// `connect <port> <command…>`; an empty list when the port is invalid (as for every builder below).
QStringList mpremoteArguments(const QString& port, const QStringList& command);
QStringList mpremoteListArguments(const QString& port, const QString& directory);
QStringList mpremoteUploadArguments(const QString& port, const QString& local, const QString& remote);
QStringList mpremoteDownloadArguments(const QString& port, const QString& remote, const QString& local);
QStringList mpremoteRemoveArguments(const QString& port, const QString& remote, bool directory);
QStringList mpremoteMakeDirectoryArguments(const QString& port, const QString& remote);
QStringList mpremoteRunArguments(const QString& port, const QString& local);
QStringList mpremoteResetArguments(const QString& port, bool soft);
QStringList mpremoteReplArguments(const QString& port);

/// 上傳檔案需要先在板子上建立的資料夾，父資料夾在前 / The folders an upload needs on the board,
/// parents first.
QStringList remoteParentDirectories(const QList<MicroPythonUpload>& uploads);
/// 在板子上建立資料夾、已存在也不算錯的 MicroPython 程式碼；路徑必須已通過 normalizedRemotePath。
/// MicroPython code that creates the folders on the board, ignoring ones that exist; the paths must
/// already have passed normalizedRemotePath.
QString makeDirectoriesCode(const QStringList& directories);
/// 把上傳分成幾個 mpremote 命令（以 `+` 串接），每個不超過 maxChars；第一個先建立資料夾。
/// 任一檔案的路徑不合法時回傳空清單。
/// Splits an upload into mpremote commands chained with `+`, each within maxChars; the first creates
/// the folders. An empty list when any path is invalid.
QList<QStringList> mpremoteUploadBatches(const QString& port, const QList<MicroPythonUpload>& uploads,
                                         qsizetype maxChars = kMaxMpremoteCommandChars);
/// 收集專案裡的 .py 檔（略過隱藏資料夾、虛擬環境、__pycache__ 等），保留資料夾結構。會讀磁碟，只能在工作執行緒呼叫。
/// Collects the project's .py files, skipping hidden folders, virtual environments, __pycache__ and
/// the like, keeping the folder structure. It reads the disk, so call it on a worker thread only.
MicroPythonProjectFiles collectMicroPythonFiles(const QString& root, int maxFiles = kMaxMicroPythonUploadFiles,
                                                qint64 maxBytes = kMaxMicroPythonUploadBytes);

}  // namespace je
