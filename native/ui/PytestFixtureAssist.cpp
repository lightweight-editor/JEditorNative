#include "ui/PytestFixtureAssist.h"

#include "syntax/DocumentMirror.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/LspManager.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonObject>
#include <QTimer>
#include <QtConcurrentRun>

#include <atomic>
#include <memory>
#include <utility>

namespace je {

namespace {

// 打字停下來多久後重新檢查 / How long typing must pause before the check runs again.
constexpr int kCheckDelayMs = 900;
// LSP CompletionItemKind.Variable
constexpr int kVariableKind = 6;
constexpr int kSortWidth = 4;

bool isPython(const CodeEditor* editor) {
    return editor != nullptr && editor->languageId() == QLatin1String("python");
}

// 在工作執行緒執行 work，完成時若 context 還在就把結果交給 done；watcher 是 context 的子物件，跟著它一起消失。
// Run work on a worker and hand the result to done while context lives; the watcher is context's child and goes with it.
template <typename Result, typename Work, typename Done>
QFutureWatcher<Result>* runWorker(QObject* context, Work work, Done done) {
    auto* watcher = new QFutureWatcher<Result>(context);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, done = std::move(done)] {
        watcher->deleteLater();
        done(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
    return watcher;
}

QString detailOf(const PytestFixture& fixture, const QString& root) {
    if (fixture.isBuiltin()) {
        return QStringLiteral("pytest");
    }
    const QString rootKey = pathKey(root);
    const QString shown = !rootKey.isEmpty() && pathKey(fixture.file).startsWith(rootKey + u'/')
                              ? QDir(root).relativeFilePath(fixture.file)
                              : QFileInfo(fixture.file).fileName();
    return QStringLiteral("%1:%2").arg(shown).arg(fixture.line + 1);
}

QJsonArray completionItems(const QString& text, const QString& file, const QString& root, const PytestSlot& slot) {
    const PytestScope scope = pytestScope(file, root, readPytestModule(text, file), PytestFixtureCache::shared());
    QJsonArray items;
    int rank = 0;
    for (const PytestFixture& fixture : pytestCandidates(scope, slot.className)) {
        if (slot.present.contains(fixture.name) || fixture.name == slot.ownFixture) {
            continue;
        }
        items.append(QJsonObject{{"label", fixture.name},
                                 {"kind", kVariableKind},
                                 {"detail", detailOf(fixture, root)},
                                 {"sortText", QStringLiteral("%1").arg(rank++, kSortWidth, 10, QChar(u'0'))}});
    }
    return items;
}

}  // namespace

bool requestPytestFixture(CodeEditor* editor, const QString& root, int position, QObject* context,
                          std::function<void(const std::optional<PytestFixture>&)> handler) {
    const SyntaxTree* syntax = isPython(editor) ? editor->syntaxTree() : nullptr;
    if (syntax == nullptr || syntax->tree() == nullptr) {
        return false;
    }
    const QString file = editor->filePath();
    const auto reference = pytestParameterAt(syntax->tree(), syntax->text(), position, file);
    if (!reference) {
        return false;
    }
    runWorker<std::optional<PytestFixture>>(
        context,
        [text = syntax->text(), file, root, name = reference->parameter.name, owner = reference->function.className,
         self = reference->function.fixture ? reference->function.line : -1] {
            const PytestScope scope = pytestScope(file, root, readPytestModule(text, file), PytestFixtureCache::shared());
            return resolvePytestFixture(scope, name, owner, self);
        },
        std::move(handler));
    return true;
}

std::optional<PytestSlot> pytestCompletionSlot(const CodeEditor* editor, int position) {
    if (!isPython(editor)) {
        return {};
    }
    return pytestParameterSlot(editor->currentText(), position, editor->filePath());
}

void requestPytestCompletions(const CodeEditor* editor, const QString& root, const PytestSlot& slot, QObject* context,
                              std::function<void(const QJsonArray&)> handler) {
    runWorker<QJsonArray>(
        context,
        [text = editor->currentText(), file = editor->filePath(), root, slot] { return completionItems(text, file, root, slot); },
        std::move(handler));
}

std::optional<PytestFixture> pytestFixtureAtCaret(const CodeEditor* editor) {
    const SyntaxTree* syntax = isPython(editor) ? editor->syntaxTree() : nullptr;
    if (syntax == nullptr || syntax->tree() == nullptr) {
        return {};
    }
    return pytestFixtureDefinitionAt(syntax->tree(), syntax->text(), editor->textCursor().position(), editor->filePath());
}

void findPytestFixtureUsages(const PytestFixture& fixture, const QString& root, const QStringList& files,
                             const QHash<QString, QString>& buffers, QObject* context,
                             std::function<void(const QList<LspLocation>&)> handler) {
    auto cancel = std::make_shared<std::atomic_bool>(false);
    auto* watcher = runWorker<QList<LspLocation>>(
        context,
        [fixture, root, files, buffers, cancel] {
            return pytestFixtureUsages(fixture, root, files, buffers, PytestFixtureCache::shared(), *cancel);
        },
        std::move(handler));
    // 情境消失（例如換了專案）時停止掃描 / Stop scanning once the context is gone (a project switch, say).
    QObject::connect(watcher, &QObject::destroyed, [cancel] { cancel->store(true); });
}

PytestFixtureInspection::PytestFixtureInspection(CodeEditor* editor, LspManager* manager, QObject* parent)
    : QObject(parent), editor_(editor), manager_(manager), delay_(new QTimer(this)) {
    delay_->setSingleShot(true);
    delay_->setInterval(kCheckDelayMs);
    connect(delay_, &QTimer::timeout, this, &PytestFixtureInspection::run);
    connect(editor_->mirror(), &DocumentMirror::changed, this, &PytestFixtureInspection::schedule);
    connect(editor_->mirror(), &DocumentMirror::reset, this, &PytestFixtureInspection::schedule);
    connect(editor_, &CodeEditor::fileLoaded, this, &PytestFixtureInspection::schedule);
    connect(editor_, &CodeEditor::saved, this, &PytestFixtureInspection::schedule);
    connect(editor_, &CodeEditor::pathChanged, this, &PytestFixtureInspection::schedule);
    connect(editor_, &CodeEditor::languageChanged, this, &PytestFixtureInspection::schedule);
    connect(editor_, &CodeEditor::largeFileModeEntered, this, &QObject::deleteLater);
    // 語言伺服器換掉編輯器的診斷之後補回這裡的；排隊執行，一定在 EditorLsp 之後
    // A language server replaces an editor's diagnostics; add these back afterwards. Queued, so it runs after EditorLsp.
    connect(
        manager_, &LspManager::diagnosticsChanged, this,
        [this](const QString& path) {
            if (!diagnostics_.isEmpty() && pathKey(path) == pathKey(editor_->filePath())) {
                merge();
            }
        },
        Qt::QueuedConnection);
    schedule();
}

bool PytestFixtureInspection::applies() const {
    const QString file = editor_->filePath();
    return isPython(editor_) && !editor_->isLargeFile() && (isPytestTestFile(file) || isPytestConftest(file));
}

void PytestFixtureInspection::schedule() {
    if (applies()) {
        delay_->start();
    } else if (!diagnostics_.isEmpty()) {
        ++serial_;
        publish({});
    }
}

void PytestFixtureInspection::run() {
    if (!applies() || editor_->isLoading()) {
        return;
    }
    const quint64 serial = ++serial_;
    const int revision = editor_->textRevision();
    const QString file = editor_->filePath();
    runWorker<QList<PytestProblem>>(
        this,
        [text = editor_->currentText(), file, root = manager_->projectRoot()] {
            return unknownPytestFixtures(text, file, root, PytestFixtureCache::shared());
        },
        [this, serial, revision, file](const QList<PytestProblem>& problems) {
            if (serial == serial_ && editor_->textRevision() == revision && editor_->filePath() == file) {
                publish(problems);
            }
        });
}

void PytestFixtureInspection::publish(const QList<PytestProblem>& problems) {
    const bool hadAny = !diagnostics_.isEmpty();
    diagnostics_.clear();
    for (const PytestProblem& problem : problems) {
        Diagnostic diagnostic;
        diagnostic.range = {{problem.line, problem.column}, {problem.line, problem.column + problem.length}};
        // PyCharm 的弱警告 / PyCharm's weak warning.
        diagnostic.severity = DiagnosticSeverity::Information;
        diagnostic.source = QString::fromLatin1(kDiagnosticSource);
        diagnostic.message = tr("Fixture '%1' not found").arg(problem.name);
        diagnostics_.append(diagnostic);
    }
    if (hadAny || !diagnostics_.isEmpty()) {
        merge();
    }
}

void PytestFixtureInspection::merge() {
    const QString source = QString::fromLatin1(kDiagnosticSource);
    QList<CodeEditor*> views = editor_->secondaryViews();
    views.prepend(editor_);
    for (CodeEditor* view : std::as_const(views)) {
        // 保留其他來源（語言伺服器、ruff、套件需求）的診斷，只換掉這裡的
        // Keep the other sources' diagnostics (language servers, ruff, requirements) and replace only these.
        QList<Diagnostic> merged;
        for (const Diagnostic& diagnostic : view->diagnostics()) {
            if (diagnostic.source != source) {
                merged.append(diagnostic);
            }
        }
        if (merged.size() != view->diagnostics().size() || !diagnostics_.isEmpty()) {
            view->setDiagnostics(merged + diagnostics_);
        }
    }
}

}  // namespace je
