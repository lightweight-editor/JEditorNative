#pragma once

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

namespace je {

/// 行內除錯值（PyCharm 的 Show Values Inline）：暫停時在行尾顯示該行用到的區域變數值。
/// Inline debugger values (PyCharm's Show Values Inline): while paused, the values of the locals a
/// line uses are shown after its end.
namespace inline_debug {

/// 全域設定，預設開啟 / A global setting, on by default.
inline constexpr char kShowValuesInlineKey[] = "debug/showValuesInline";
/// 停下的那行往上最多看這麼多行 / How far above the stopped line the scope may reach.
inline constexpr int kMaxScopeLines = 200;
/// 值超過這個長度就截斷 / Values longer than this are clipped.
inline constexpr int kMaxValueChars = 60;

/// 一個行內值；value 已截斷，changed 表示和上一次停下時不同。
/// One inline value; value is already clipped, and changed means it differs from the previous stop.
struct InlineValue {
    QString name;
    QString value;
    bool changed = false;
};

/// lines 是文件從 firstLine 到停下那行（最後一行）的文字。找出停下那行所在的函式（模組層級的框架則是模組），
/// 從它的開頭到停下那行，每行用到的名稱依出現順序列出；略過字串、註解、屬性名稱、關鍵字參數與內層的
/// def／class。回傳文件行號（0 起算）對應名稱。
/// lines holds the document from firstLine through the stopped line (the last one). Finds the function
/// enclosing the stopped line (the module for a module-level frame) and lists, from its start to the
/// stopped line, the names each line uses in order of appearance; strings, comments, attribute names,
/// keyword arguments and nested def or class bodies are skipped. Keys are 0-based document lines.
QMap<int, QStringList> namesByLine(const QStringList& lines, int firstLine);

/// 換行改成空白，超過 limit 個字元時截斷並加上省略號 / Newlines become spaces; past limit characters the
/// value is cut and ends with an ellipsis.
QString clipValue(const QString& value, int limit = kMaxValueChars);

/// 依各行的名稱與框架的值（名稱→原始值）組出要畫的值；框架裡沒有的名稱不顯示。
/// The values to paint for each line, from its names and the frame's values (name → raw value);
/// names the frame does not have are left out.
QMap<int, QList<InlineValue>> inlineValues(const QMap<int, QStringList>& names, const QHash<QString, QString>& values,
                                           const QSet<QString>& changed);

/// 一行的顯示文字，例如 "a: 1, b: 'x'"（也用在測試）/ A line's text, such as "a: 1, b: 'x'" (also for tests).
QString inlineText(const QList<InlineValue>& values);

/// 記住每個框架上一次停下時的值，找出改變的名稱。框架鍵由呼叫端決定（檔案、函式與深度）。
/// Remembers each frame's values at the previous stop to find the names that changed. The caller picks
/// the frame key (file, function and depth).
class InlineValueHistory {
public:
    /// 程式繼續執行：這次停下時看到的值成為下次比較的基準。
    /// The program resumes: the values seen at this stop become the baseline for the next one.
    void advance();
    /// 記下這個框架目前的值，回傳和上一次停下相比改變或新出現的名稱；第一次看到的框架沒有改變。
    /// Record a frame's current values and return the names that changed or appeared since the previous
    /// stop; a frame seen for the first time has none.
    QSet<QString> record(const QString& frameKey, const QHash<QString, QString>& values);
    void clear();

private:
    QHash<QString, QHash<QString, QString>> previous_;
    QHash<QString, QHash<QString, QString>> current_;
};

}  // namespace inline_debug

}  // namespace je
