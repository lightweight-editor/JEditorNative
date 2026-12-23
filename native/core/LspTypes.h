#pragma once

#include <atomic>
#include <functional>
#include <optional>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringView>

namespace je {

/// LSP 位置：行從 0 起算，欄以 UTF-16 計（與 QString 相同）。
/// An LSP position: 0-based line, column in UTF-16 units (the same units as QString).
struct LspPosition {
    int line = 0;
    int character = 0;
    friend bool operator==(const LspPosition&, const LspPosition&) = default;
};

struct LspRange {
    LspPosition start;
    LspPosition end;
    friend bool operator==(const LspRange&, const LspRange&) = default;
};

struct LspLocation {
    QString path;
    LspRange range;
};

struct LspTextEdit {
    LspRange range;
    QString newText;
    int version = -1;
};

using WorkspaceEdits = QHash<QString, QList<LspTextEdit>>;
using WorkspaceEditReply = std::function<void(bool)>;

/// 只接受合法、本機檔案的文字修改。混合檔案操作的請求一律不部分執行。
/// Accept well-formed local text edits. Do not partially apply requests with resource operations.
WorkspaceEdits checkedWorkspaceEdit(const QJsonValue& result);

enum class DiagnosticSeverity { Error = 1, Warning = 2, Information = 3, Hint = 4 };

struct Diagnostic {
    LspRange range;
    DiagnosticSeverity severity = DiagnosticSeverity::Error;
    QString message;
    QString source;
    QString code;
    /// Notebook 的座標是儲存格內的 UTF-16 位置。一般檔案維持 -1。
    /// Notebook ranges are UTF-16 offsets inside a cell. Ordinary files keep -1.
    int notebookCell = -1;
};

struct CompletionEntry {
    QString label;
    QString detail;
    QString filterText;
    QString sortText;
    QString insertText;
    int kind = 0;
    bool hasEdit = false;
    LspTextEdit edit;
    qsizetype sourceIndex = 0;
    /// labelDetails：名稱來自哪個模組，例如 "(import collections)" / labelDetails: where the name comes from.
    QString origin;
    /// 游標以外的修改，自動匯入的 import 行就在這裡 / Edits away from the caret: the line that imports the name.
    QList<LspTextEdit> additionalEdits;
    /// 伺服器要等 completionItem/resolve 才給 additionalEdits 時的原始項目，否則為空
    /// The original item when the server gives additionalEdits only through completionItem/resolve, else empty.
    QJsonObject unresolved;
    /// 回答的伺服器在這次查詢中的順序 / Which server of the lookup answered.
    qsizetype server = 0;
};

struct SymbolEntry {
    QString name;
    QString detail;
    int kind = 0;
    int depth = 0;
    LspPosition position;
};

/// 檔案路徑與 file:// URI 互轉 / Convert between file paths and file:// URIs.
QString pathToUri(const QString& path);
QString uriToPath(const QString& uri);

/// 比較路徑用的鍵：絕對、整理過；Windows 上不分大小寫（伺服器回傳的磁碟代號常是小寫）。
/// A key for comparing paths: absolute and cleaned; case-insensitive on Windows, where servers
/// often send the drive letter in lower case. On macOS the system links /var, /tmp and /etc and
/// their /private targets give the same key, so a resolved path matches the path the user opened.
QString pathKey(const QString& path);

/// macOS 上把 /private/var、/private/tmp、/private/etc 改回系統連結的形式；其他平台原樣傳回。
/// On macOS, folds /private/var, /private/tmp and /private/etc back to their system links; elsewhere
/// returns the path unchanged.
QString withoutSystemAlias(const QString& path);

/// macOS 上 /var、/tmp、/etc 這些系統連結本身傳回 true（其下的路徑不算）；其他平台一律 false。
/// True for the macOS system links /var, /tmp and /etc themselves (not for paths below them);
/// always false elsewhere.
bool isSystemLink(const QString& path);

QJsonObject toJson(const LspPosition& position);
QJsonObject toJson(const LspRange& range);
LspPosition parsePosition(const QJsonValue& value);
LspRange parseRange(const QJsonValue& value);

/// 解析 publishDiagnostics 的 diagnostics 陣列 / Parse the diagnostics array of publishDiagnostics.
QList<Diagnostic> parseDiagnostics(const QJsonArray& array);

/// 解析 definition / references 的結果（Location、Location[] 或 LocationLink[]）。
/// Parse a definition or references result: Location, Location[] or LocationLink[].
QList<LspLocation> parseLocations(const QJsonValue& result);

/// 把 hover 結果轉成純文字 / Turn a hover result into plain text.
QString parseHoverText(const QJsonValue& result);

/// 先用 filterText 篩選，再依 sortText 與伺服器順序保留前 300 項。取消時不回傳部分結果。
/// Match filterText before keeping the top 300 by sortText and server order. Cancellation discards all rows.
QList<CompletionEntry> parseCompletions(const QJsonValue& result, QStringView prefix = {}, const std::atomic_bool* cancel = nullptr);

QList<LspTextEdit> parseTextEdits(const QJsonValue& result);

/// 補全項目的 additionalTextEdits；格式不對、太多或太長時沒有值，不能只套用一部分
/// A completion item's additionalTextEdits, or nothing when malformed, too many or too long: never apply only some.
std::optional<QList<LspTextEdit>> parseAdditionalEdits(const QJsonObject& item);

/// 把一組編輯套用到一段文字（換行為 \n）；用於沒有開著的檔案。
/// Apply a set of edits to a text with \n line breaks; used for files that are not open.
QString applyTextEdits(const QString& text, QList<LspTextEdit> edits);

/// 解析 WorkspaceEdit：每個檔案路徑對應它的編輯 / Parse a WorkspaceEdit into the edits of each file path.
QHash<QString, QList<LspTextEdit>> parseWorkspaceEdit(const QJsonValue& result);

/// 解析 documentSymbol（階層或扁平），攤平成依出現順序的清單。
/// Parse documentSymbol (hierarchical or flat) into one list in document order.
QList<SymbolEntry> parseDocumentSymbols(const QJsonValue& result);

/// 符號種類的簡短名稱 / A short name for a symbol kind.
QString symbolKindName(int kind);

/// 補全種類的單字母標記 / A one-letter marker for a completion kind.
QString completionKindMarker(int kind);

}  // namespace je
