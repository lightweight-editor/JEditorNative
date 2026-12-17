#pragma once

#include <QHash>
#include <QList>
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

    QList<int> lines(const QString& path) const;
    bool contains(const QString& path, int line) const;
    void toggle(const QString& path, int line);
    /// 換掉某檔的全部中斷點（清單為空就移除該檔）/ Replace a file's breakpoints (an empty list removes the file).
    void setLines(const QString& path, QList<int> lines);
    /// 有中斷點的檔案（原始路徑）/ Files that have breakpoints, by their original path.
    QStringList paths() const;
    void clear();

    QStringList save() const;
    void load(const QStringList& entries);

signals:
    void changed(const QString& path);

private:
    QHash<QString, QList<int>> lines_;
    QHash<QString, QString> originalPaths_;
};

}  // namespace je
