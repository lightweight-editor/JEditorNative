#include "core/AgentLaunch.h"

#include "core/AgentSessions.h"
#include "core/LspTypes.h"
#include "core/RemoteJobs.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>

namespace je {

namespace {

// 只有 Windows 有 .cmd 檔 / Only Windows has .cmd files.
[[maybe_unused]] constexpr qsizetype kMaxBatchBytes = 64 * 1024;

QString baseName(const QString& command) {
    return QFileInfo(QDir::fromNativeSeparators(QProcess::splitCommand(command).value(0))).completeBaseName().toLower();
}

}  // namespace

const QList<AgentProgram>& knownAgents() {
    static const QList<AgentProgram> agents{
        {QStringLiteral("Claude Code"), QStringLiteral("claude")},
        {QStringLiteral("Codex"), QStringLiteral("codex")},
        {QStringLiteral("Gemini CLI"), QStringLiteral("gemini")},
    };
    return agents;
}

QString agentName(const QString& command) {
    const QString program = baseName(command);
    const auto known = std::find_if(knownAgents().cbegin(), knownAgents().cend(), [&program](const AgentProgram& agent) { return agent.command == program; });
    return known == knownAgents().cend() ? program : known->name;
}

QStringList agentArguments(const QString& command, const QString& prompt, const QString& claudeHooksFile) {
    QStringList arguments = QProcess::splitCommand(command).mid(1);
    const QString program = baseName(command);
    if (program == u"claude" && !claudeHooksFile.isEmpty() && !arguments.contains("--settings")) {
        arguments.append({QStringLiteral("--settings"), claudeHooksFile});
    }
    if (prompt.isEmpty()) {
        return arguments;
    }
    if (program == u"gemini") {
        arguments.append("--prompt-interactive=" + prompt);
    } else {
        // 提示可能以減號開頭，也可能接在能收好幾個值的參數後面
        // The prompt may start with a dash, or follow an option that takes several values.
        arguments.append({QStringLiteral("--"), prompt});
    }
    return arguments;
}

QString npmEntryPoint(const QString& batch) {
    static const QRegularExpression pattern(QStringLiteral(R"re("%_prog%"\s+"%(?:~dp0|dp0%)\\([^"%]+\.[cm]?js)"\s+%\*)re"), QRegularExpression::CaseInsensitiveOption);
    return QDir::fromNativeSeparators(pattern.match(batch).captured(1));
}

QStringList findAgentProgram(const QString& program, const QProcessEnvironment& environment, const QString& project) {
    const QFileInfo typed(QDir::fromNativeSeparators(program));
    if (typed.isAbsolute()) {
        const bool runnable = typed.isFile() && typed.isExecutable() && typed.suffix().compare(u"cmd", Qt::CaseInsensitive) != 0
                              && typed.suffix().compare(u"bat", Qt::CaseInsensitive) != 0;
        return runnable ? QStringList{typed.filePath()} : QStringList();
    }
    if (program.contains(u'/') || program.contains(u'\\')) {
        return {};
    }
    const QString name = program.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive) ? program.chopped(4) : program;
    if (const QString found = trustedClient(name, environment, project); !found.isEmpty()) {
        return {found};
    }
#ifdef Q_OS_WIN
    // 不執行批次檔：cmd.exe 會把提示裡的 & 與 % 當成指令 / Batch files are never run, as cmd.exe would take & and % in the prompt for commands.
    const QString inside = pathKey(project) + u'/';
    for (const QString& entry : environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
        const QDir folder(QDir::fromNativeSeparators(entry));
        QFile batch(folder.filePath(name + ".cmd"));
        if (!folder.isAbsolute() || folder.path().startsWith("//") || (!project.isEmpty() && (pathKey(folder.path()) + u'/').startsWith(inside)) || !batch.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QString script = npmEntryPoint(QString::fromUtf8(batch.read(kMaxBatchBytes)));
        const QString node = trustedClient(QStringLiteral("node"), environment, project);
        if (!script.isEmpty() && !node.isEmpty() && QFileInfo(folder.filePath(script)).isFile()) {
            return {node, QDir::cleanPath(folder.filePath(script))};
        }
        return {};
    }
#endif
    return {};
}

QString writeClaudeHooks(const QString& folder, const QString& helper) {
    const QString path = QDir(folder).filePath(QStringLiteral("claude.json"));
    const QByteArray wanted = QJsonDocument(claudeStatusHooks(helper)).toJson();
    QFile existing(path);
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == wanted) {
        return path;
    }
    existing.close();
    QSaveFile file(path);
    const bool written = QDir().mkpath(folder) && file.open(QIODevice::WriteOnly) && file.write(wanted) == wanted.size() && file.commit();
    return written ? path : QString();
}

}  // namespace je
