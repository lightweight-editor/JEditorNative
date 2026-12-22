#include "core/AssistantBackends.h"

#include "core/AnsiText.h"
#include "core/LspTypes.h"
#include "core/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

#include <algorithm>

namespace je {

namespace {

constexpr char kBackendKey[] = "assistant/backend";
constexpr char kCommandPrefix[] = "assistant/command/";

// cmd.exe 會解讀的字元；批次檔的參數有這些就可能被當成另一個命令
// Characters cmd.exe interprets; in a batch file's argument they could start another command.
constexpr char kBatchSpecial[] = "&|<>^%\"!()";

bool isBatch(const QString& program) {
#ifdef Q_OS_WIN
    const QString suffix = QFileInfo(program).suffix().toLower();
    return suffix == QLatin1String("cmd") || suffix == QLatin1String("bat");
#else
    // 只有 Windows 會經 cmd.exe 執行批次檔 / Only Windows runs batch files through cmd.exe.
    Q_UNUSED(program)
    return false;
#endif
}

// Windows 由副檔名決定能否執行；其他平台要有執行權限
// Windows decides by the extension; elsewhere the execute permission is required.
bool runnable(const QFileInfo& info) {
#ifdef Q_OS_WIN
    return info.isFile();
#else
    return info.isFile() && info.isExecutable();
#endif
}

QStringList programNames(const QString& name) {
#ifdef Q_OS_WIN
    if (!QFileInfo(name).suffix().isEmpty()) {
        return {name};
    }
    // npm 安裝的命令列工具（codex、gemini）在 Windows 上是 .cmd / npm-installed tools (codex, gemini) are .cmd on Windows.
    return {name + QStringLiteral(".exe"), name + QStringLiteral(".cmd"), name + QStringLiteral(".bat")};
#else
    return {name};
#endif
}

}  // namespace

const QList<AssistantBackend>& assistantBackends() {
    static const QList<AssistantBackend> backends{
        {QLatin1String(kAssistantApiBackend), QT_TR_NOOP("Claude API (claude-opus-5-5)"), {}},
        {QStringLiteral("openai"), QT_TR_NOOP("OpenAI-compatible API"), {}},
        {QStringLiteral("claude"), QStringLiteral("Claude Code (claude -p)"), QStringLiteral("claude -p")},
        {QStringLiteral("codex"), QStringLiteral("Codex CLI (codex exec)"), QStringLiteral("codex exec --skip-git-repo-check -")},
        {QStringLiteral("gemini"), QStringLiteral("Gemini CLI (gemini -p)"),
         QStringLiteral("gemini -p \"Answer the request given on standard input.\"")},
        {QStringLiteral("agy"), QStringLiteral("Antigravity CLI (agy -p)"), QStringLiteral("agy -p {prompt}")},
        {QLatin1String(kAssistantCustomBackend), QT_TR_NOOP("Custom command"), {}},
    };
    return backends;
}

AssistantBackend assistantBackend(const QString& id) {
    for (const AssistantBackend& backend : assistantBackends()) {
        if (backend.id == id) {
            return backend;
        }
    }
    return assistantBackends().first();
}

QString savedAssistantBackend() {
    return assistantBackend(openSettings()->value(QLatin1StringView(kBackendKey)).toString()).id;
}

void saveAssistantBackend(const QString& id) {
    openSettings()->setValue(QLatin1StringView(kBackendKey), assistantBackend(id).id);
}

QString assistantCommand(const QString& id) {
    const QString saved = openSettings()->value(QLatin1StringView(kCommandPrefix) + id).toString().trimmed();
    return saved.isEmpty() ? assistantBackend(id).command : saved;
}

void saveAssistantCommand(const QString& id, const QString& command) {
    const auto settings = openSettings();
    const QString key = QLatin1StringView(kCommandPrefix) + id;
    // 跟預設相同就不存，之後預設改了才跟得上 / Matching the default is not stored, so a later default applies.
    if (command.trimmed().isEmpty() || command.trimmed() == assistantBackend(id).command) {
        settings->remove(key);
    } else {
        settings->setValue(key, command.trimmed());
    }
}

QString findAssistantProgram(const QString& name, const QProcessEnvironment& environment, const QString& project) {
    if (QDir::isAbsolutePath(name)) {
        const QFileInfo info(name);
        return info.isFile() && info.isExecutable() ? info.absoluteFilePath() : QString();
    }
    if (name.contains(u'/') || name.contains(u'\\')) {
        return {};
    }
    // 專案是工作目錄；同名程式不能從專案或相對的 PATH 項目攔截
    // The project is the working directory; a same-named program there or on a relative PATH entry must not win.
    const QString inside = pathKey(project) + u'/';
    const auto paths = environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    for (const QString& entry : paths) {
        const QString directory = QDir::fromNativeSeparators(entry);
        if (!QDir::isAbsolutePath(directory) || directory.startsWith(QStringLiteral("//"))) {
            continue;
        }
        for (const QString& file : programNames(name)) {
            const QFileInfo info(QDir(directory).filePath(file));
            const QString absolute = runnable(info) ? withoutSystemAlias(info.canonicalFilePath()) : QString();
            if (!absolute.isEmpty() && (project.isEmpty() || !pathKey(absolute).startsWith(inside))) {
                return absolute;
            }
        }
    }
    return {};
}

bool batchSafeArgument(const QString& argument) {
    for (const QChar c : argument) {
        if (c.unicode() < u' ' || QLatin1StringView(kBatchSpecial).contains(c)) {
            return false;
        }
    }
    return true;
}

AssistantInvocation assistantInvocation(const QString& command, const QString& prompt, const QProcessEnvironment& environment,
                                        const QString& project) {
    AssistantInvocation invocation;
    QStringList parts = QProcess::splitCommand(command);
    if (parts.isEmpty()) {
        invocation.problem = QCoreApplication::translate("AssistantPanel", "Set the command line for this assistant first.");
        return invocation;
    }
    invocation.program = findAssistantProgram(parts.takeFirst(), environment, project);
    if (invocation.program.isEmpty()) {
        invocation.problem =
            QCoreApplication::translate("AssistantPanel", "%1 was not found on PATH.").arg(QProcess::splitCommand(command).first());
        return invocation;
    }
    const QString placeholder = QLatin1String(kAssistantPromptPlaceholder);
    for (QString& part : parts) {
        if (part.contains(placeholder)) {
            invocation.promptOnStdin = false;
            part.replace(placeholder, prompt);
        }
    }
    if (!invocation.promptOnStdin && prompt.size() > kMaxArgumentPrompt) {
        invocation.problem = QCoreApplication::translate("AssistantPanel", "The question is too long for a command-line argument. "
                                                         "Untick Include the current file, or use a tool that reads "
                                                         "standard input.");
        return invocation;
    }
    if (isBatch(invocation.program) && !std::all_of(parts.cbegin(), parts.cend(), batchSafeArgument)) {
        invocation.problem = QCoreApplication::translate("AssistantPanel", "%1 is a batch file, and cmd.exe would interpret "
                                                         "characters in the question. Use a command that reads the "
                                                         "question from standard input.")
                                 .arg(QFileInfo(invocation.program).fileName());
        return invocation;
    }
    invocation.arguments = parts;
    return invocation;
}

QString cliConversationPrompt(const QList<CliExchange>& earlier, const QString& question) {
    if (earlier.isEmpty()) {
        return question;
    }
    QString prompt = QStringLiteral("Earlier in this conversation:\n\n");
    for (const CliExchange& exchange : earlier) {
        prompt += QStringLiteral("User: %1\n\nAssistant: %2\n\n").arg(exchange.question, exchange.answer);
    }
    return prompt + QStringLiteral("Now answer this:\n\n") + question;
}

QString cliPlainText(AnsiParser& parser, const QString& output) {
    QString text;
    for (const AnsiSpan& span : parser.feed(output)) {
        text += span.text;
    }
    text.remove(u'\r');
    return text;
}

}  // namespace je
