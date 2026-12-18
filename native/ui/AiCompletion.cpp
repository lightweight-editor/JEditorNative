#include "ui/AiCompletion.h"

#include "core/ClaudeChat.h"
#include "core/RemoteJobs.h"
#include "ui/AssistantPanel.h"
#include "ui/CodeEditor.h"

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
