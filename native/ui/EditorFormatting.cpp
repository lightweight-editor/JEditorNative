#include "ui/EditorLsp.h"

#include "core/BackgroundTasks.h"
#include "core/JsonFormat.h"
#include "core/LspClient.h"
#include "core/PluginExecution.h"
#include "core/ReplaceInFiles.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/LspManager.h"

#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrentRun>

namespace je {
namespace {

constexpr qsizetype kMaxFormatEdits = 50000;
constexpr int kServerTimeoutMs = 30000;

enum class Provider { Json, Ruff, Server };

struct Request {
    Provider provider;
    QString tool;
    QString root;
    QString file;
    QString text;
    JsonFormatOptions style;
    QJsonValue edits;
};

struct Result {
    std::optional<QString> text = {};
    QString error = {};
};

Result formatRuff(const Request& request, const std::atomic_bool& cancel) {
    using Outcome = PluginResult::Outcome;
    const auto result = runPythonFormatter(request.tool, request.root, request.file, request.text, cancel);
    switch (result.outcome) {
    case Outcome::Success:
        return {result.detail};
    case Outcome::MissingProgram:
        return {{}, request.tool == QLatin1String("ruff")
                        ? QObject::tr("Install ruff or a language server that formats to reformat Python")
                        : QObject::tr("Install %1 in the project's environment or on PATH to reformat Python").arg(request.tool)};
    case Outcome::TooLarge:
        return {{}, QObject::tr("The input or output of %1 is too large").arg(result.title)};
    case Outcome::Cancelled:
        return {};
    default:
        return {{}, QObject::tr("%1 failed: %2").arg(result.title, result.detail.trimmed())};
    }
}

Result prepare(const Request& request, const std::atomic_bool& cancel) {
    if (cancel.load()) {
        return {};
    }
    if (request.provider == Provider::Ruff) {
        return formatRuff(request, cancel);
    }
    if (request.provider == Provider::Json) {
        QString error;
        auto formatted = formatJson(request.text, request.style, &error, &cancel);
        return formatted ? Result{std::move(formatted)} : Result{{}, QObject::tr("Cannot format JSON: %1").arg(error)};
    }
    if (request.edits.isNull() || (request.edits.isArray() && request.edits.toArray().isEmpty())) {
        return {};
    }
    // 拒絕越界或重疊的編輯，避免只套用部分回覆。
    // Reject the entire response if ranges overlap or refer outside the original document.
    if (request.edits.isArray() && request.edits.toArray().size() <= kMaxFormatEdits) {
        const QJsonObject changes{{pathToUri(request.file), request.edits}};
        auto edits = checkedWorkspaceEdit(QJsonObject{{"changes", changes}});
        if (edits.size() == 1) {
            auto result = prepareWorkspaceReplacement(request.file, request.text, std::move(*edits.begin()), cancel);
            if (result.count) {
                return {std::move(result.text)};
            }
        }
    }
    return {{}, QObject::tr("The language server returned invalid or oversized formatting edits.")};
}

}  // namespace

class EditorLsp::Formatting final : public QObject {
public:
    static void start(EditorLsp* link, Provider provider, const QString& tool = QStringLiteral("ruff")) {
        auto* editor = link->editor_;
        if (editor->isReadOnly() || editor->isLoading() || editor->isSaving()) {
            emit link->formattingFinished(false);
            return;
        }
        if (link->formatting_) {
            link->formatting_->stop();
        }
        auto* job = new Formatting(link, provider, tool);
        link->formatting_ = job;
        if (provider == Provider::Server) {
            job->requestEdits();
        } else {
            job->prepareText();
        }
    }

    ~Formatting() override {
        cancel_->store(true);
        cancelRequest();
    }

private:
    Formatting(EditorLsp* link, Provider provider, const QString& tool)
        : QObject(link), link_(link), editor_(link->editor_), revision_(editor_->textRevision()),
          input_{provider, tool, link->manager_->projectRoot(), editor_->filePath(), editor_->currentText(),
                 {editor_->indentWidth(), editor_->usesTabs(), editor_->languageId() == "jsonc"}, {}} {
        const auto title = tr("Formatting %1…").arg(editor_->displayName());
        task_ = BackgroundTasks::instance().start(this, title, [this] { stop(); });
        connect(editor_, &CodeEditor::pathChanged, this, &Formatting::stop);
        connect(editor_, &CodeEditor::languageChanged, this, &Formatting::stop);
        connect(editor_->mirror(), &DocumentMirror::changed, this, &Formatting::stop);
        connect(editor_->mirror(), &DocumentMirror::reset, this, &Formatting::stop);
    }

    void cancelRequest() {
        if (client_ && requestId_ >= 0) {
            const int id = std::exchange(requestId_, -1);
            client_->cancelRequest(id);
        }
    }

    void stop() {
        if (cancel_->exchange(true)) {
            return;
        }
        cancelRequest();
        BackgroundTasks::instance().finish(task_);
        deleteLater();
        emit link_->formattingFinished(changed_);
    }

    void requestEdits() {
        client_ = link_->formattingClient();
        if (client_ == nullptr) {
            stop();
            return;
        }
        auto* owner = link_->owner_ ? link_->owner_.data() : link_;
        connect(owner, &EditorLsp::sessionChanged, this, &Formatting::stop);
        const QJsonObject params{{"textDocument", link_->documentId()},
                                 {"options", QJsonObject{{"tabSize", editor_->indentWidth()}, {"insertSpaces", !editor_->usesTabs()}}}};
        requestId_ = client_->request("textDocument/formatting", params, this,
            [this](const QJsonValue& result, const QJsonObject& error) {
                requestId_ = -1;
                if (cancel_->load()) {
                    return;
                }
                if (!error.isEmpty()) {
                    stop();
                    emit link_->message(error.value("message").toString());
                    return;
                }
                input_.edits = result;
                prepareText();
            });
        QTimer::singleShot(kServerTimeoutMs, this, [this] {
            if (!cancel_->load() && requestId_ >= 0) {
                stop();
                emit link_->message(tr("Formatter timed out."));
            }
        });
    }

    void prepareText() {
        auto* watcher = new QFutureWatcher<Result>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
            if (cancel_->load()) {
                return;
            }
            const Result result = watcher->future().takeResult();
            if (revision_ != editor_->textRevision() || editor_->filePath() != input_.file || editor_->isReadOnly()
                || editor_->isSaving() || link_->manager_->projectRoot() != input_.root) {
                emit link_->message(tr("The file changed while formatting; formatting skipped"));
            } else if (!result.error.isEmpty()) {
                emit link_->message(result.error);
            } else if (result.text) {
                // 先記下再套用：套用時文件的變更訊號就會結束這個工作 / Noted before applying, because the document's
                // change signal ends this job while the text is replaced.
                changed_ = *result.text != editor_->currentText();
                editor_->replaceDocumentText(*result.text);
            }
            stop();
        });
        watcher->setFuture(QtConcurrent::run(pluginCommandPool(), [input = input_, cancel = cancel_] {
            return prepare(input, *cancel);
        }));
    }

    EditorLsp* link_;
    CodeEditor* editor_;
    const int revision_;
    Request input_;
    std::shared_ptr<std::atomic_bool> cancel_ = std::make_shared<std::atomic_bool>(false);
    BackgroundTasks::Id task_ = 0;
    QPointer<LspClient> client_;
    int requestId_ = -1;
    bool changed_ = false;
};

void EditorLsp::format() {
    if (formattingClient() != nullptr) {
        Formatting::start(this, Provider::Server);
    } else if (editor_->languageId() == "python") {
        formatWithRuff();
    } else if (editor_->languageId().startsWith(QStringLiteral("json"))) {
        Formatting::start(this, Provider::Json);
    } else {
        emit message(tr("No formatter for this file"));
        emit formattingFinished(false);
    }
}

bool EditorLsp::canFormat() const {
    const QString language = editor_->languageId();
    return formattingClient() != nullptr || language == QLatin1String("python") || language.startsWith(QStringLiteral("json"));
}

void EditorLsp::formatWithRuff() {
    formatWithTool(QStringLiteral("ruff"));
}

void EditorLsp::formatWithTool(const QString& tool) {
    Formatting::start(this, Provider::Ruff, tool);
}

}  // namespace je
