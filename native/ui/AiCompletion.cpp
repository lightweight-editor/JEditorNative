#include "ui/AiCompletion.h"

#include "core/AnsiText.h"
#include "core/AssistantBackends.h"
#include "core/ClaudeChat.h"
#include "core/OpenAiChat.h"
#include "core/RemoteJobs.h"
#include "ui/AssistantPanel.h"
#include "ui/CodeEditor.h"

#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcess>
#include <QRegularExpression>
#include <QTextCursor>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr qsizetype kBeforeChars = 8000;
constexpr qsizetype kAfterChars = 2000;
constexpr int kMaxCompletionTokens = 1024;
constexpr qsizetype kMaxErrorChars = 400;

const char* const kCompletionSystem =
    "You are the code completion engine of a Python IDE. You receive the code before and after the cursor. "
    "Reply with only the code to insert at the cursor: finish the current line, or the current statement when it "
    "is short. No explanation, no Markdown, and do not repeat code that is already there.";

}  // namespace

AiCompletion::AiCompletion(QStringList command, QObject* parent) : QObject(parent), command_(std::move(command)) {}

AiCompletion::~AiCompletion() {
    if (process_) {
        process_->disconnect(this);
        process_->kill();
    }
}

QString AiCompletion::cleanCompletion(const QString& text) {
    static const QRegularExpression fence(QStringLiteral("^\\s*```[A-Za-z0-9_+-]*\\n(.*?)\\n?```\\s*$"),
                                          QRegularExpression::DotMatchesEverythingOption);
    const auto match = fence.match(text);
    QString code = match.hasMatch() ? match.captured(1) : text;
    while (code.endsWith(u'\n')) {
        code.chop(1);
    }
    return code;
}

void AiCompletion::complete(CodeEditor* editor) {
    if (!editor || process_) {
        return;
    }
    editor_ = editor;
    position_ = editor->textCursor().position();
    revision_ = editor->textRevision();
    const QString text = editor->toPlainText();
    const qsizetype start = std::max<qsizetype>(0, position_ - kBeforeChars);
    const QString prompt = QStringLiteral("File: %1\n<code_before>%2</code_before>\n<code_after>%3</code_after>")
                               .arg(editor->filePath(), text.mid(start, position_ - start), text.mid(position_, kAfterChars));
    if (savedAssistantBackend() == QLatin1String(kAssistantOpenAiBackend)) {
        completeWithOpenAi(prompt);
        return;
    }
    if (const QString backend = savedAssistantBackend(); backend != QLatin1String(kAssistantApiBackend)) {
        completeWithTool(backend, QString::fromLatin1(kCompletionSystem) + QStringLiteral("\n\n") + prompt,
                         QFileInfo(editor->filePath()).absolutePath());
        return;
    }
    const QByteArray body = claudeRequestBody(QString::fromLatin1(kCompletionSystem),
                                              {{QStringLiteral("user"), QJsonArray{QJsonObject{{"type", "text"}, {"text", prompt}}}}},
                                              QStringLiteral("low"), kMaxCompletionTokens);
    emit message(tr("Asking Claude for a completion…"));
    auto* watcher = new QFutureWatcher<AssistantPanel::Credential>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, body] {
        watcher->deleteLater();
        const auto credential = watcher->result();
        const QStringList program = command_.isEmpty()
                                        ? QStringList{trustedClient(QStringLiteral("curl"), QProcessEnvironment::systemEnvironment(), {})}
                                        : command_;
        if (!credential.problem.isEmpty() || program.first().isEmpty()) {
            emit message(credential.problem.isEmpty() ? tr("curl.exe was not found on PATH.") : credential.problem);
            return;
        }
        auto* process = new QProcess(this);
        process_ = process;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QLatin1String(kClaudeCredentialVariable), credential.value);
        process->setProcessEnvironment(environment);
        connect(process, &QProcess::finished, this, [this, process] {
            process_ = nullptr;
            process->deleteLater();
            finish(process->readAllStandardOutput(), QString::fromUtf8(process->readAllStandardError()).trimmed());
        });
        process->start(program.first(), program.mid(1) + claudeCurlArguments(credential.bearer));
        process->write(body);
        process->closeWriteChannel();
    });
    watcher->setFuture(QtConcurrent::run(&AssistantPanel::findCredential));
}

void AiCompletion::completeWithTool(const QString& backend, const QString& prompt, const QString& folder) {
    const AssistantInvocation invocation =
        assistantInvocation(assistantCommand(backend), prompt, QProcessEnvironment::systemEnvironment(), folder);
    if (!invocation.problem.isEmpty()) {
        emit message(invocation.problem);
        return;
    }
    emit message(tr("Asking the AI assistant for a completion…"));
    auto* process = new QProcess(this);
    process_ = process;
    if (QFileInfo(folder).isDir()) {
        process->setWorkingDirectory(folder);
    }
    const auto done = [this, process] {
        if (process_ != process) {
            return;
        }
        process_ = nullptr;
        process->deleteLater();
        const bool failed = process->error() == QProcess::FailedToStart || process->exitStatus() != QProcess::NormalExit
                            || process->exitCode() != 0;
        if (failed) {
            // 錯誤通常在最後幾行 / The error is usually in the last lines.
            const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed().right(kMaxErrorChars);
            emit message(tr("The assistant command failed.") + u' ' + (error.isEmpty() ? process->errorString() : error));
            return;
        }
        AnsiParser ansi;
        insertAnswer(cliPlainText(ansi, QString::fromUtf8(process->readAllStandardOutput())));
    };
    connect(process, &QProcess::finished, this, done);
    connect(process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done();
        }
    });
    process->start(invocation.program, invocation.arguments);
    if (invocation.promptOnStdin) {
        process->write(prompt.toUtf8());
    }
    process->closeWriteChannel();
}

// OpenAI 相容的服務：和助理用同一個端點與金鑰規則，整段回答收齊後才插入
// An OpenAI-compatible service: the assistant's endpoint and key rule, inserting once the whole answer is in.
void AiCompletion::completeWithOpenAi(const QString& prompt) {
    const OpenAiEndpoint endpoint = savedOpenAiEndpoint();
    const QString url = openAiChatUrl(endpoint.baseUrl);
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    const QStringList program =
        command_.isEmpty() ? QStringList{trustedClient(QStringLiteral("curl"), environment, {})} : command_;
    if (url.isEmpty() || endpoint.model.isEmpty() || program.first().isEmpty()) {
        emit message(program.first().isEmpty() ? tr("curl.exe was not found on PATH.")
                                               : tr("Choose the server address and model with Endpoint…"));
        return;
    }
    const QString key = environment.value(QLatin1String(kOpenAiKeyEnvironment));
    const bool withKey = !key.isEmpty() && openAiSendsKey(url);
    QProcessEnvironment child = environment;
    child.remove(QLatin1String(kOpenAiCredentialVariable));
    if (withKey) {
        child.insert(QLatin1String(kOpenAiCredentialVariable), key);
    }
    emit message(tr("Asking %1 for a completion…").arg(endpoint.model));
    auto* process = new QProcess(this);
    process_ = process;
    process->setProcessEnvironment(child);
    const auto done = [this, process] {
        if (process_ != process) {
            return;
        }
        process_ = nullptr;
        process->deleteLater();
        OpenAiStream stream;
        stream.feed(process->readAllStandardOutput());
        stream.finish();
        const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed().left(kMaxErrorChars);
        if (!stream.error().isEmpty()) {
            emit message(stream.error() + (error.isEmpty() ? QString() : u' ' + error));
            return;
        }
        insertAnswer(stream.takeText());
    };
    connect(process, &QProcess::finished, this, done);
    connect(process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done();
        }
    });
    process->start(program.first(), program.mid(1) + openAiCurlArguments(url, withKey));
    process->write(openAiRequestBody(endpoint.model, QString::fromLatin1(kCompletionSystem), {}, prompt));
    process->closeWriteChannel();
}

void AiCompletion::insertAnswer(const QString& text) {
    const QString code = cleanCompletion(text);
    if (code.isEmpty()) {
        emit message(tr("The assistant suggested nothing here."));
        return;
    }
    emit message(insertSelected(editor_, revision_, position_, code)
                     ? tr("Completion inserted and selected. Type to replace it or undo to remove it.")
                     : tr("The file changed while waiting, so the completion was discarded."));
}

void AiCompletion::finish(const QByteArray& output, const QString& error) {
    ClaudeStream stream;
    stream.feed(output);
    stream.finish();
    QString text;
    for (const auto& block : stream.content()) {
        text += block.toObject().value("text").toString();
    }
    const QString code = cleanCompletion(text);
    if (!stream.error().isEmpty() || code.isEmpty()) {
        emit message(stream.error().isEmpty() ? tr("Claude suggested nothing here.") : stream.error() + u' ' + error);
        return;
    }
    emit message(insertSelected(editor_, revision_, position_, code)
                     ? tr("Completion inserted and selected. Type to replace it or undo to remove it.")
                     : tr("The file changed while waiting, so the completion was discarded."));
}

// 等待期間有編輯或移動游標就不插入，避免放錯位置 / Skip it if the text or caret moved while waiting.
bool AiCompletion::insertSelected(CodeEditor* editor, int revision, int position, const QString& code) {
    if (!editor || editor->textRevision() != revision || editor->textCursor().position() != position) {
        return false;
    }
    QTextCursor cursor = editor->textCursor();
    cursor.insertText(code);
    cursor.setPosition(position);
    cursor.setPosition(position + static_cast<int>(code.size()), QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    return true;
}

}  // namespace je
