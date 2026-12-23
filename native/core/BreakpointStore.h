#pragma once

#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>

namespace je {

/// 一次文字編輯在行上的範圍（0 起算），用來讓中斷點跟著文字移動。
/// The rows one text edit spans (0-based), used to keep breakpoints with their text.
struct LineEdit {
    int startRow = 0;
    int startColumn = 0;
    int oldEndRow = 0;
    int newEndRow = 0;
    /// 這次編輯沒有刪掉任何文字 / The edit removed no text.
    bool pureInsertion = false;
};

/// 依一次編輯移動中斷點所在的行：被刪掉的行上的中斷點消失，後面的跟著平移。
/// Move breakpoint lines through one edit: breakpoints on deleted lines go away, later ones shift.
/// Returns sorted, unique lines.
QList<int> shiftBreakpointLines(const QList<int>& lines, const LineEdit& edit);

/// 一行經過一次編輯後的新行號；那一行被刪掉時回傳 -1 / A line's number after one edit, or -1 when it was deleted.
int shiftLine(int line, const LineEdit& edit);

/// 中斷點的條件、命中次數條件與記錄訊息（PyCharm 的 Condition、Pass count 與 Log message）。
/// A breakpoint's condition, hit condition and log message (PyCharm's Condition, Pass count and Log message).
struct BreakpointOptions {
    QString condition;
    QString hitCondition;
    /// 有內容時只印出訊息、不停下來 / When set, the breakpoint prints this and does not stop.
    QString logMessage;
    /// 停用的中斷點保留在行號區但不送給除錯器 / A disabled breakpoint stays in the gutter but is not sent.
    bool enabled = true;
    /// 暫時的中斷點停一次就自動拿掉（Ctrl+Alt+Shift+F8）/ A temporary breakpoint removes itself after one stop.
    bool temporary = false;
    bool isEmpty() const {
        return condition.isEmpty() && hitCondition.isEmpty() && logMessage.isEmpty() && enabled && !temporary;
    }
    friend bool operator==(const BreakpointOptions&, const BreakpointOptions&) = default;
};

/// 中斷點清單與設定檔字串互轉（每個檔案一筆："行,行<Tab>路徑"）。
/// Convert breakpoints to and from settings strings, one per file: "line,line<Tab>path".
QStringList encodeBreakpoints(const QHash<QString, QList<int>>& byPath);
QHash<QString, QList<int>> decodeBreakpoints(const QStringList& entries);

/// 專案的中斷點：以 pathKey 為鍵，分頁關掉後仍保留。行號從 0 起算。
/// The project's breakpoints, keyed by pathKey and kept when tabs close. Lines are 0-based.
class BreakpointStore : public QObject {
    Q_OBJECT

public:
    explicit BreakpointStore(QObject* parent = nullptr);

    /// 隱式共用的快照，讓工作執行緒能讀取標記，不必逐檔呼叫 GUI 物件。
    /// Implicitly shared data allows a worker to resolve marks without querying the UI per file.
    struct Snapshot {
        QHash<QString, QList<int>> lines;
        QHash<QString, QString> paths;
    };
    Snapshot snapshot() const { return {lines_, originalPaths_}; }

    QList<int> lines(const QString& path) const;
    bool contains(const QString& path, int line) const;
    void toggle(const QString& path, int line);
    /// 換掉某檔的全部中斷點（清單為空就移除該檔）/ Replace a file's breakpoints (an empty list removes the file).
    void setLines(const QString& path, QList<int> lines);
    /// 有中斷點的檔案（原始路徑）/ Files that have breakpoints, by their original path.
    QStringList paths() const;
    void clear();

    /// 依一次編輯移動某檔的中斷點，選項跟著行走 / Move a file's breakpoints through an edit, options included.
    void applyEdit(const QString& path, const LineEdit& edit);

    BreakpointOptions options(const QString& path, int line) const;
    /// 設定選項；空的選項表示一般中斷點 / Set the options; empty options mean a plain breakpoint.
    void setOptions(const QString& path, int line, const BreakpointOptions& options);

    /// 函式中斷點：進入叫這個名字的函式時停下來，不必知道它在哪個檔案。以函式名稱為鍵，記錄訊息不適用。
    /// Function breakpoints stop on entry to any function with this name, wherever it is defined. Keyed by the
    /// function's name; the log message does not apply.
    QMap<QString, BreakpointOptions> functions() const { return functions_; }
    void setFunction(const QString& name, const BreakpointOptions& options = {});
    void removeFunction(const QString& name);

    /// 暫時停用所有中斷點（PyCharm 的 Mute Breakpoints）/ Disable every breakpoint for now (PyCharm's Mute Breakpoints).
    bool isMuted() const { return muted_; }
    void setMuted(bool muted);

    QStringList save() const;
    void load(const QStringList& entries);

signals:
    void changed(const QString& path);
    void functionsChanged();
    void mutedChanged(bool muted);

private:
    QHash<QString, QList<int>> lines_;
    QHash<QString, QString> originalPaths_;
    QHash<QString, QHash<int, BreakpointOptions>> options_;
    QMap<QString, BreakpointOptions> functions_;
    bool muted_ = false;
};

}  // namespace je
