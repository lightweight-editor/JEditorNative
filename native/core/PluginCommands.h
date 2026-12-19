#pragma once

#include <QHash>
#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace je {

/// 外掛指令與排版程式的適用條件（docs/plugins.md 的 `when`）；空的條件一律成立。
/// When a plugin command or formatter applies (`when` in docs/plugins.md); empty conditions always hold.
struct CommandWhen {
    QStringList files;
    QStringList languages;
    QStringList projectFiles;
};

/// 指令輸出送到哪裡 / Where a command's output goes.
enum class CommandOutput { Run, Terminal, Log, ReplaceSelection, ReplaceDocument, Silent };

/// 外掛提供的一個選單指令（第 2 版格式）/ One menu command a plugin contributes (format version 2).
struct PluginCommand {
    QString pluginId;
    QString id;
    QString title;
    /// Tools/<子選單>、Run、Code、VCS、ProjectView 或 Editor / Tools/<Sub>, Run, Code, VCS, ProjectView or Editor.
    QString menu;
    QStringList command;
    QString workingDirectory;
    CommandOutput output = CommandOutput::Run;
    CommandWhen when;
    QString shortcut;
    QString confirm;
    QList<std::pair<QString, QString>> environment;
};

struct PluginFormatter {
    QString pluginId;
    QStringList languages;
    QStringList command;
    CommandWhen when;
};

/// 掛在既有語言上的第二個語言伺服器（例如 JavaScript 的 ESLint）/ A second language server attached to an existing language (ESLint for JavaScript, say).
struct PluginLanguageServer {
    QString pluginId;
    QString language;
    QStringList command;
    CommandWhen when;
    /// "formatting": true：整份文件的排版改由這個附加伺服器做 / "formatting": true: this additional server formats
    /// whole documents instead of the primary one.
    bool formatting = false;
};

struct PluginFileTemplate {
    QString pluginId;
    QString name;
    QString extension;
    QString body;
};

struct PluginSetting {
    QString key;
    QString title;
    QString defaultValue;
};

/// 解析第 2 版的各個陣列；格式不對的項目略過並把原因寫進 warnings，不影響其餘項目。
/// Parse the format-2 arrays; a malformed entry is skipped with its reason added to warnings, and the
/// rest are kept.
QList<PluginCommand> parsePluginCommands(const QJsonArray& array, const QString& pluginId, QStringList* warnings);
QList<PluginFormatter> parsePluginFormatters(const QJsonArray& array, const QString& pluginId, QStringList* warnings);
QList<PluginFileTemplate> parsePluginFileTemplates(const QJsonArray& array, const QString& pluginId, QStringList* warnings);
QList<PluginSetting> parsePluginSettings(const QJsonArray& array, QStringList* warnings);
QList<PluginLanguageServer> parsePluginLanguageServers(const QJsonArray& array, const QString& pluginId, QStringList* warnings);

CommandOutput commandOutputFromName(const QString& name, bool* ok);

/// 執行指令時可用的變數值 / The variable values available when a command runs.
struct CommandContext {
    QString file;
    QString projectRoot;
    QString selection;
    int line = 0;
    int column = 0;
    QString python;
    QString pluginDir;
    QString language;
    QHash<QString, QString> settings;
    QHash<QString, QString> inputs;
};

/// 判斷檔案是否存在 / Tells whether a file exists.
using PathExists = std::function<bool(const QString& path)>;

/// 條件是否成立：files 比對目前檔名（萬用字元），languages 比對語言，projectFiles 至少一個存在於專案根目錄。
/// Whether the conditions hold: files are globs matched against the current file name, languages
/// against its language, and at least one of projectFiles must exist in the project root.
bool commandApplies(const CommandWhen& when, const CommandContext& context, const PathExists& exists);

/// 指令與環境變數裡所有不同的 ${input:提示}，依出現順序 / Every distinct ${input:prompt}, in order of appearance.
QStringList commandInputPrompts(const QStringList& arguments, const QList<std::pair<QString, QString>>& environment);

/// 代入變數。參數已經拆好，所以值裡的空白不會變成新參數；只含變數而且值全空的參數會被拿掉。
/// Substitute variables. The arguments are already split, so spaces in a value never make a new
/// argument; an argument whose variables are all empty is dropped.
QStringList substituteCommandArguments(const QStringList& arguments, const CommandContext& context);
QString substituteCommandText(const QString& text, const CommandContext& context);

/// 找程式：絕對路徑直接用；否則依序找 extraDirs 與 PATH，Windows 上補 PATHEXT（.exe、.cmd…）。
/// Find a program: an absolute path is used as is; otherwise extraDirs then PATH are searched, adding
/// PATHEXT extensions (.exe, .cmd…) on Windows.
QString resolveCommandProgram(const QString& program, const QStringList& extraDirs, const QStringList& pathDirs,
                              const QStringList& extensions, const PathExists& exists);

/// 真正交給 QProcess 的程式與參數 / The program and arguments actually handed to QProcess.
struct LaunchPlan {
    QString program;
    QStringList arguments;
    /// 非空時改用原生命令列（只有經 cmd.exe 時），QProcess 不再替參數加引號
    /// When set (only through cmd.exe), the native command line is used and QProcess adds no quoting.
    QString nativeArguments;
    QString error;
};

/// 批次檔（.cmd、.bat）不能直接以參數清單啟動：Windows 會交給 cmd.exe 重新解析整行（CVE-2024-24576）。
/// npm／npx 就改用 node 執行它們的 JavaScript 入口，完全不經 cmd；其他批次檔才用 cmd.exe /d /s /v:off /c，
/// 而且含 cmd 無法安全跳脫的字元（" % ! 換行）的參數一律拒絕。
/// A batch file (.cmd, .bat) cannot be started from an argument list: Windows hands the whole line to
/// cmd.exe to parse again (CVE-2024-24576). npm and npx therefore run their JavaScript entry through
/// node, never touching cmd; other batch files go through cmd.exe /d /s /v:off /c, and an argument
/// holding a character cmd cannot escape safely (" % ! or a line break) is refused.
LaunchPlan planLaunch(const QString& resolvedProgram, const QStringList& arguments, const PathExists& exists);

}  // namespace je
