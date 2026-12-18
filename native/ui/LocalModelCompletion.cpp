#include "ui/LocalModelCompletion.h"

#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "ui/AiCompletion.h"
#include "ui/CodeEditor.h"

#include <QPointer>
#include <QProcess>

#include <algorithm>

namespace je {

namespace {

constexpr qsizetype kBeforeChars = 4000;
constexpr qsizetype kAfterChars = 1000;
constexpr char kKindKey[] = "completion/localKind";
constexpr char kUrlKey[] = "completion/localUrl";
constexpr char kModelKey[] = "completion/localModel";
constexpr char kOpenAiKind[] = "openai";

}  // namespace

LocalModelCompletion::LocalModelCompletion(QStringList command, QObject* parent) : QObject(parent), command_(std::move(command)) {}

LocalModelCompletion::~LocalModelCompletion() {
    if (process_) {
        process_->disconnect(this);
        process_->kill();
    }
}

LocalModelConfig LocalModelCompletion::storedConfig() {
    const auto settings = openSettings();
    LocalModelConfig config;
    config.kind = settings->value(QLatin1StringView(kKindKey)).toString() == QLatin1String(kOpenAiKind) ? LocalModelConfig::Kind::OpenAiCompatible
                                                                                                      : LocalModelConfig::Kind::Ollama;
    config.url = settings->value(QLatin1StringView(kUrlKey), config.url).toString();
    config.model = settings->value(QLatin1StringView(kModelKey)).toString();
    return config;
}

void LocalModelCompletion::storeConfig(const LocalModelConfig& config) {
    const auto settings = openSettings();
    settings->setValue(QLatin1StringView(kKindKey), config.kind == LocalModelConfig::Kind::OpenAiCompatible ? QStringLiteral("openai")
                                                                                                           : QStringLiteral("ollama"));
    settings->setValue(QLatin1StringView(kUrlKey), config.url);
    settings->setValue(QLatin1StringView(kModelKey), config.model);
}

void LocalModelCompletion::complete(CodeEditor* editor, const LocalModelConfig& config) {
    if (!editor || process_) {
        return;
    }
    if (const QString problem = config.problem(); !problem.isEmpty()) {
        emit message(problem);
        return;
    }
    const QStringList program = command_.isEmpty()
                                    ? QStringList{trustedClient(QStringLiteral("curl"), QProcessEnvironment::systemEnvironment(), {})}
                                    : command_;
    if (program.first().isEmpty()) {
        emit message(tr("curl.exe was not found on PATH."));
        return;
    }
    const int position = editor->textCursor().position();
    const int revision = editor->textRevision();
    const QString text = editor->toPlainText();
    const qsizetype start = std::max<qsizetype>(0, position - kBeforeChars);
    auto* process = new QProcess(this);
    process_ = process;
    connect(process, &QProcess::finished, this, [this, process, config, editor = QPointer<CodeEditor>(editor), position, revision] {
        process_ = nullptr;
        process->deleteLater();
        QString error;
        const auto completion = parseLocalCompletion(config, process->readAllStandardOutput(), &error);
        const QString code = completion ? AiCompletion::cleanCompletion(*completion) : QString();
        if (code.isEmpty()) {
            emit message(error.isEmpty() ? tr("The local model suggested nothing here.") : error);
            return;
        }
        emit message(AiCompletion::insertSelected(editor, revision, position, code)
                         ? tr("Completion inserted and selected. Type to replace it or undo to remove it.")
                         : tr("The file changed while waiting, so the completion was discarded."));
    });
    emit message(tr("Asking the local model for a completion…"));
    process->start(program.first(), program.mid(1) + localCompletionCurlArguments(config));
    process->write(localCompletionBody(config, text.mid(start, position - start), text.mid(position, kAfterChars)));
    process->closeWriteChannel();
}

}  // namespace je
