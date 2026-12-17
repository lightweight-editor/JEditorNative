#pragma once

#include <QList>
#include <QString>

#include <memory>
#include <optional>

struct TSTree;

namespace je {

/// 一段要換掉的文字（QString 位置）/ A span of text to replace, in QString positions.
struct SourceEdit {
    int start = 0;
    int end = 0;
    QString text;
};

/// 意圖動作需要的檔案資訊 / What intentions need to know about the file.
struct IntentionContext {
    QString filePath;
    QString projectRoot;
    /// 產生 docstring 的格式：rest、google、numpy、plain / Docstring format: rest, google, numpy or plain.
    QString docstringStyle = QStringLiteral("rest");
};

/// 一個可用的意圖動作與它的結果；caret 是套用之後的游標位置（-1 表示不動）。
/// One applicable intention and its result; caret is the caret position after applying (-1 leaves it).
struct IntentionOffer {
    QString id;
    QString title;
    QList<SourceEdit> edits;
    int caret = -1;
    /// 不改文字、只放到剪貼簿的動作用 / For actions that copy to the clipboard instead of editing.
    QString clipboard;
    int selectionLength = 0;
};

/// 游標處所有可用的 PyCharm Python 意圖動作（Alt+Enter），按 Alt+Enter 時才計算。
/// Every PyCharm Python intention available at the caret (Alt+Enter), computed only when asked.
QList<IntentionOffer> pythonIntentions(const TSTree* tree, const QString& text, int position,
                                       const IntentionContext& context = {});

/// 把一組不重疊的編輯套到文字上 / Apply a set of non-overlapping edits to a text.
QString applySourceEdits(QString text, QList<SourceEdit> edits);

/// 未設別名的單一匯入名稱與其起點 / A simple unaliased import and its name offset.
struct ImportBinding {
    int start;
    QString name;
};

std::optional<ImportBinding> importBindingAt(const TSTree* tree, const QString& text, int position);
std::optional<IntentionOffer> addImportAlias(const TSTree* tree, const QString& text, const ImportBinding& binding,
                                              const QList<int>& highlights, const QString& alias);

struct TreeDeleter {
    void operator()(TSTree* tree) const;
};
using PythonTree = std::unique_ptr<TSTree, TreeDeleter>;

/// 解析一段 Python（測試與一次性的轉換用；編輯器用自己的增量語法樹）。
/// Parse Python text, for tests and one-off transformations; editors use their incremental tree.
PythonTree parsePython(const QString& text);

}  // namespace je

namespace je {

/// PyCharm 在 def 下一行打 """ 再按 Enter 時補上的 docstring 骨架；不在那種位置時回傳空值。
/// The docstring stub PyCharm fills in when """ + Enter is typed on the line after a def; nothing elsewhere.
std::optional<IntentionOffer> docstringOnEnter(const QString& text, int position, const QString& style);

/// 由 signatureHelp 的參數標籤取出可用關鍵字傳入的參數名（遇到 *args、** 停止，/ 之前的不算）。
/// Parameter names usable as keywords, from signatureHelp labels (stops at *args or **, positional-only ones excluded).
QStringList keywordParameterNames(const QStringList& labels);

/// 用參數名把呼叫的位置引數改成關鍵字引數，或反過來 / Name a call's positional arguments, or drop the names.
std::optional<IntentionOffer> addKeywordArgumentNames(const TSTree* tree, const QString& text, int position,
                                                      const QStringList& parameters);
std::optional<IntentionOffer> removeKeywordArgumentNames(const TSTree* tree, const QString& text, int position,
                                                         const QStringList& parameters);

/// 語言伺服器的 hover 文字裡的變數型別，例如 "(variable) x: int" → "int"。
/// The variable type in a language server's hover text, e.g. "(variable) x: int" → "int".
std::optional<QString> hoverVariableType(const QString& hover);
/// 游標處可以加型別註解的變數（指派的左邊、沒有註解）/ The variable at the caret that can take an annotation.
std::optional<int> annotatableVariableAt(const TSTree* tree, const QString& text, int position);
std::optional<IntentionOffer> annotateVariable(const TSTree* tree, const QString& text, int position, const QString& type);

}  // namespace je

namespace je {

/// 游標所在呼叫的左括號後面一格（問參數名稱用）/ Just after the opening parenthesis of the call at the caret.
std::optional<int> pythonCallArgumentsStart(const TSTree* tree, int position);

}  // namespace je
