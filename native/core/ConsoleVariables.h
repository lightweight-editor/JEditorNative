#pragma once

#include <QByteArray>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// Python Console 變數窗格的一列（PyCharm 的 Special Variables 檢視）。
/// One row of the Python Console's variables pane (PyCharm's variables view).
struct ConsoleVariable {
    QString name;
    QString type;
    QString value;
    /// 容器的長度；不是容器時為 -1 / A container's length, -1 for anything else.
    qint64 count = -1;
    bool expandable = false;
};

/// 一個敘述跑完後主控台全域變數的摘要 / The console's globals after a statement finished.
struct ConsoleSnapshot {
    qint64 sequence = 0;
    /// "python" 或 "ipython" / "python" or "ipython".
    QString shell;
    QList<ConsoleVariable> variables;
    /// 變數太多，只列出前面一部分 / Too many variables: only the first ones are listed.
    bool truncated = false;
};

/// 變數在樹裡的位置：頂層名稱，加上每一層子項的索引。
/// A variable's place in the tree: its top-level name plus the child index at each level.
struct ConsoleVariablePath {
    QString name;
    QList<int> indexes;
    bool operator==(const ConsoleVariablePath&) const = default;
};

/// 展開一個變數的回覆 / The answer to expanding one variable.
struct ConsoleChildren {
    qint64 id = 0;
    ConsoleVariablePath path;
    QList<ConsoleVariable> children;
    bool truncated = false;
    QString error;
};

/// 通道資料夾裡讀到的東西 / What was read from the channel folder.
struct ConsoleChannelUpdate {
    std::optional<ConsoleSnapshot> snapshot;
    QList<ConsoleChildren> children;
};

/// 主控台與編輯器之間的通道：一個私有資料夾，檔案都以改名的方式出現，使用者的輸出永遠不會被誤讀。
/// The channel between the console and the editor: a private folder whose files appear by rename only,
/// so nothing the user prints can ever be misread as data.
namespace console_channel {
inline constexpr char kChannelEnv[] = "JEDITOR_CONSOLE_CHANNEL";
inline constexpr char kIPythonEnv[] = "JEDITOR_CONSOLE_IPYTHON";
/// 存在時橋接才計算摘要（窗格隱藏時不花時間）/ Snapshots are computed only while this file exists.
inline constexpr char kEnabledFile[] = "enabled";
inline constexpr char kBridgeFile[] = "jeditor_console.py";
}  // namespace console_channel

/// 解析橋接寫的摘要；格式不對時回傳 nullopt。字串與筆數都有上限，主控台裡的程式碼不能讓編輯器吃掉大量記憶體。
/// Parse a snapshot written by the bridge, nullopt when malformed. Strings and counts are capped, so code
/// in the console cannot make the editor hold large amounts of memory.
std::optional<ConsoleSnapshot> parseConsoleSnapshot(const QByteArray& json);
std::optional<ConsoleChildren> parseConsoleChildren(const QByteArray& json);

/// 要求展開 path 的內容；path 的名稱空白時要求重送一份摘要。
/// Ask for the children of path; an empty name asks for a fresh snapshot instead.
QByteArray consoleChildrenRequest(qint64 id, const ConsoleVariablePath& path);
/// 把 Python 字面值 value 指定給 path（頂層名稱或內建 list、dict 的一項）；橋接只用 ast.literal_eval 讀它。
/// 成功時橋接送出新摘要，失敗時以帶 error 的展開回覆答覆。
/// Assign the Python literal value to path (a top-level name or an item of a built-in list or dict); the bridge
/// reads it with ast.literal_eval only. Success brings a fresh snapshot, failure an expansion answer with an error.
QByteArray consoleSetRequest(qint64 id, const ConsoleVariablePath& path, const QString& value);
/// 設值時可輸入的最長字面值，讓要求留在橋接的大小上限內 / The longest literal a set request may carry, keeping
/// the request under the bridge's size limit.
inline constexpr qsizetype kMaxConsoleValueChars = 1000;
QString consoleRequestFileName(qint64 id);

/// 讀通道資料夾：最新的摘要（序號大於 lastSequence 的）與所有展開回覆，讀過的檔案會刪掉。
/// 會碰磁碟，只能在工作執行緒呼叫。
/// Read the channel folder: the newest snapshot (above lastSequence) and every expansion answer; the files
/// read are deleted. It touches the disk, so call it on a worker thread only.
ConsoleChannelUpdate readConsoleChannel(const QString& folder, qint64 lastSequence);

/// 內嵌的橋接程式 / The embedded bridge script.
QByteArray consoleBridgeScript();
/// 用橋接啟動互動直譯器的指令：保留 Python 自己的 REPL（-i），橋接不在 __main__ 留下任何名稱。
/// The command that starts the interactive interpreter through the bridge: Python's own REPL (-i) is kept
/// and the bridge leaves no name behind in __main__.
QStringList consoleCommand(const QString& interpreter, const QString& bridgePath);
/// 加上通道資料夾與 IPython 選項的環境 / The environment with the channel folder and the IPython choice.
QProcessEnvironment consoleEnvironment(QProcessEnvironment environment, const QString& channel, bool useIPython);

}  // namespace je
