#pragma once

#include "core/PluginCommands.h"
#include "core/ProjectFileChange.h"
#include "core/RunConfig.h"

#include <QMutex>

#include <memory>

class QTemporaryDir;
class QThreadPool;

namespace je {

inline constexpr int kMaxPluginEditUnits = 128 * 1024;

struct ExpandedPluginCommand {
    QStringList arguments;
    QString directory;
    QList<std::pair<QString, QString>> environment;
};

/// 展開後的參數、環境與工作目錄共用長度上限。超過時不可執行殘缺的指令。
/// Apply one budget across arguments, environment and directory. Never run a partial expansion.
std::optional<ExpandedPluginCommand> expandPluginCommand(const PluginCommand& command, const CommandContext& context);

struct PluginInvocation {
    PluginCommand command;
    QString directory;
    QList<PluginSetting> settings;
};

struct PluginRequest {
    /// 排版用第一個符合專案條件的外掛，其他指令只有一個選項。
    /// Formatting uses the first applicable plugin. Other commands have a single candidate.
    QList<PluginInvocation> candidates;
    CommandContext context;
    QString input;
    QString discoveredPython;
};

class PluginResources final {
public:
    ~PluginResources();
    QString directory(const QString& root, const std::atomic_bool& cancel, QString* error);

private:
    QMutex mutex_;
    QHash<QString, std::shared_ptr<QTemporaryDir>> folders_;
};

struct PluginResult {
    enum class Outcome { Run, Terminal, Success, Cancelled, Inapplicable, EmptyCommand, MissingProgram,
                         UnsafeCommand, StartFailure, Failed, TooLarge };
    Outcome outcome;
    QString title = {};
    QString detail = {};
    RunCommand launch = {};
    int exitCode = 0;
};

QThreadPool* pluginCommandPool();
PluginResult runRuffFormatter(const QString& root, const QString& file, const QString& text, const std::atomic_bool& cancel);
/// 內建的 Python 排版程式（都從標準輸入讀、標準輸出寫）：ruff、black、autopep8、yapf
/// The built-in Python formatters, all stdin to stdout: ruff, black, autopep8 and yapf.
const QStringList& pythonFormatterTools();
/// tool 不是 pythonFormatterTools 之一時回傳 MissingProgram / An unknown tool gives MissingProgram.
PluginResult runPythonFormatter(const QString& tool, const QString& root, const QString& file, const QString& text,
                                const std::atomic_bool& cancel);

PluginResult executePlugin(const PluginRequest& request, PluginResources& resources, const std::atomic_bool& cancel);

struct PluginTemplateRequest {
    PluginFileTemplate entry;
    QString root;
    QString selectedPath;
    QString name;
};

struct PluginTemplateResult {
    ProjectFileResult file;
    int caret = 0;
};

PluginTemplateResult createPluginFile(const PluginTemplateRequest& request, const std::atomic_bool& cancel);

}  // namespace je
