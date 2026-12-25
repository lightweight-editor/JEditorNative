#pragma once

#include "core/LspTypes.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <utility>

namespace je {

struct ProjectChanges;

/// 一個快速修正或重構動作（codeAction 結果的一項）/ One quick fix or refactoring (an entry of a codeAction result).
struct CodeActionEntry {
    QString title;
    QString kind;
    bool preferred = false;
    bool hasEdit = false;
    QHash<QString, QList<LspTextEdit>> edit;
    /// 要伺服器執行的指令（command 與 arguments），沒有時為空物件 / The command to run on the server, or empty.
    QJsonObject command;
    /// 原始物件：編輯與指令都沒有時要用 codeAction/resolve 補齊 / The raw object, for codeAction/resolve.
    QJsonObject raw;
    /// 來自檢查伺服器（ruff）而不是主要伺服器；套用時要送回同一個伺服器
    /// Offered by the linter (ruff) rather than the primary server; applying it goes back to the same server.
    bool fromLinter = false;
    /// 提出它的附加伺服器（見 ExtraServerSpec::id）；主要伺服器的為空 / The additional server that offered it
    /// (see ExtraServerSpec::id); empty for the primary server's.
    QString serverId;
};

/// 解析 codeAction 結果（Command 或 CodeAction 的陣列）；停用的略過，偏好的排最前面。
/// Parse a codeAction result (an array of Command or CodeAction); disabled ones are dropped and
/// preferred ones come first.
QList<CodeActionEntry> parseCodeActions(const QJsonValue& result);
CodeActionEntry parseCodeAction(const QJsonObject& object);

/// 函式簽名與它每個參數在簽名文字裡的範圍（UTF-16 位移）/ A signature and each parameter's span in its label.
struct SignatureInfo {
    QString label;
    QString documentation;
    QList<std::pair<int, int>> parameters;
    int activeParameter = -1;
};

struct SignatureHelpResult {
    QList<SignatureInfo> signatures;
    int activeSignature = 0;
    bool isEmpty() const { return signatures.isEmpty(); }
};

SignatureHelpResult parseSignatureHelp(const QJsonValue& result);

/// 可摺疊的區段：startLine 保持可見，startLine+1 到 endLine 收起來。
/// A foldable region: startLine stays visible, startLine+1 to endLine are hidden.
struct FoldRange {
    int startLine = 0;
    int endLine = 0;
    friend bool operator==(const FoldRange&, const FoldRange&) = default;
};

QList<FoldRange> parseFoldingRanges(const QJsonValue& result);

/// 依縮排推算摺疊區段（沒有語法樹也沒有伺服器時用）；空白行跟著後面的區塊走。
/// Fold regions inferred from indentation, for files with neither a syntax tree nor a server;
/// blank lines belong to the block that follows them.
QList<FoldRange> indentationFoldRanges(const QString& text);

/// 依起始行排序，同一行只留最大的，去掉不到兩行的。
/// Sort by start line, keep the largest region per start line and drop those under two lines.
QList<FoldRange> normalizeFoldRanges(QList<FoldRange> ranges);

/// 自訂摺疊區段：PyCharm 的 `# region 名稱` … `# endregion`（也認 //、--、<!-- 開頭）；可巢狀。
/// Custom folding regions: PyCharm's `# region name` … `# endregion` (also after //, -- or <!--); nestable.
struct NamedRegion {
    FoldRange range;
    QString name;
};
QList<NamedRegion> customRegions(const QString& text);

/// 把診斷轉回 LSP 的 JSON，放進 codeAction 的 context / A diagnostic back as LSP JSON, for a codeAction context.
QJsonObject toJson(const Diagnostic& diagnostic);

/// 專案檔案的變動，寫成 workspace/didChangeWatchedFiles 的 FileEvent 清單。
/// The project's file changes as the FileEvent list of workspace/didChangeWatchedFiles.
QJsonArray fileEvents(const QString& root, const ProjectChanges& changes);

}  // namespace je
