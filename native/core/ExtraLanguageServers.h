#pragma once

#include "core/LspFeatures.h"
#include "core/LspTypes.h"
#include "core/PluginCommands.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <utility>

namespace je {

/// 主要伺服器以外、掛在同一個語言上的附加伺服器（Python 的 ruff、JavaScript 的 ESLint 與 Tailwind…）。
/// An additional server attached to a language besides its primary one (ruff for Python, ESLint and Tailwind for
/// JavaScript…).
struct ExtraServerSpec {
    /// 在同一個語言裡固定的識別：builtin:<程式>、plugin:<外掛>:<序號> 或 setting:<序號>
    /// A stable identity within the language: builtin:<program>, plugin:<plugin>:<index> or setting:<index>.
    QString id;
    /// 尚未解析成絕對路徑的指令 / The command, its program not yet resolved to an absolute path.
    QStringList command;
    /// 這個伺服器負責整份文件的排版（取代主要伺服器）/ This server formats whole documents, in place of the primary.
    bool formatting = false;
};

/// 解析附加伺服器時需要的設定與外掛資料 / The settings and plugin data the additional servers are resolved from.
struct ExtraServerSources {
    /// linter/<語言> 的值：空的用預設，none 全部停用，否則每一行一個指令（取代內建預設；舊的單一指令照樣可讀）。
    /// The linter/<language> value: empty means the defaults, none turns every one off, otherwise one command per
    /// line, replacing the built-in default (an old single command still reads the same).
    QString setting;
    /// 不用內建預設（例如 Python 已附 ty 時不再預設 ruff）/ Leave out the built-in default (no default ruff once ty is bundled).
    bool skipBuiltIn = false;
    QList<PluginLanguageServer> plugins;
    /// 外掛的資料夾（給 ${pluginDir}）；內建外掛回傳空字串 / A plugin's folder for ${pluginDir}; empty for built-in ones.
    std::function<QString(const QString& pluginId)> pluginDirectory;
};

/// 語言本身的附加伺服器預設值（目前只有 Python 的 ruff server）/ A language's own default additional servers (ruff server for Python).
QList<QStringList> builtInExtraServers(const QString& languageId);

/// 某語言在某專案要啟動的所有附加伺服器，依序：設定或內建預設，再來是條件成立的外掛伺服器；相同指令只留第一個。
/// Every additional server to start for a language in a project, in order: the setting or the built-in default, then
/// the plugin servers whose conditions hold. A repeated command is kept once.
QList<ExtraServerSpec> resolveExtraServers(const QString& languageId, const QString& projectRoot,
                                           const ExtraServerSources& sources, const PathExists& exists);

/// 第一個負責排版的附加伺服器的位置，沒有時 -1 / The index of the first additional server that formats, or -1.
qsizetype formattingServerIndex(const QList<ExtraServerSpec>& specs);

/// 每個伺服器的診斷各自保存：publishDiagnostics 只換掉發送它的那個伺服器的部分，空的就移除。
/// Each server's diagnostics are kept apart: a publishDiagnostics replaces only its sender's set, and an empty set is removed.
void replaceServerDiagnostics(QHash<QString, QList<Diagnostic>>& byServer, const QString& serverKey, QList<Diagnostic> diagnostics);

/// 依伺服器鍵排序後串起來；呼叫端讓主要伺服器的鍵排在最前（例如空字串）。
/// Joined in server-key order; the caller gives the primary server the key that sorts first (an empty one, say).
QList<Diagnostic> mergeServerDiagnostics(const QHash<QString, QList<Diagnostic>>& byServer);

/// 補全合併：主要伺服器在前，其後依序接附加伺服器的，label 與 kind 都相同的只留第一個。
/// Merge completions: the primary server's first, then each additional server's, keeping the first of entries with the
/// same label and kind.
QList<CompletionEntry> mergeCompletions(const QList<QList<CompletionEntry>>& perServer);

/// 程式碼動作串接：主要伺服器的在前，附加伺服器的標上來源（套用時要送回同一個伺服器）。
/// Concatenate code actions: the primary server's first, then the additional servers', each marked with where it came
/// from, since applying it must go back to the same server.
QList<CodeActionEntry> concatCodeActions(QList<CodeActionEntry> primary,
                                         const QList<std::pair<QString, QList<CodeActionEntry>>>& extras);

/// hover：主要伺服器有內容就只用它；沒有時接上附加伺服器的非空內容。
/// Hover: the primary server's text when it has any; otherwise the additional servers' non-empty texts.
QString mergeHoverText(const QString& primary, const QStringList& extras);

}  // namespace je
