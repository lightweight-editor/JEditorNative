// RefactorIntegration 的程式碼整理：整理 import、排版對話框、Inspect Code，以及 Generate 的覆寫／實作方法。
// The clean-up part of RefactorIntegration: Optimize Imports, the Reformat File dialog, Inspect Code
// and Generate's Override / Implement Methods.

#include "ui/RefactorIntegration.h"

#include "core/CodeInspection.h"
#include "core/FileIndex.h"
#include "core/InspectionRules.h"
#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/RefactorTask.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QMenu>
#include <QPointer>
#include <QProcess>
#include <QRadioButton>
#include <QStringDecoder>
#include <QTextDocument>
#include <QVBoxLayout>

#include <memory>

namespace je {

namespace {

constexpr int kMaxDocumentCharacters = 1024 * 1024;
constexpr int kMaxOutput = 4 * kMaxDocumentCharacters;
constexpr int kMaxEditCharacters = 128 * 1024;
constexpr int kMaxEditLines = 4000;
constexpr int kStartTimeoutMs = 5000;
constexpr int kFormatTimeoutMs = 30000;
constexpr int kProcessPollMs = 50;

enum class CleanupStatus { Failed, Unavailable, Success };

struct CleanupResult {
    CleanupStatus status = CleanupStatus::Failed;
    std::optional<LspTextEdit> edit;
};

std::optional<QByteArray> ruffOutput(QProcess& process, const std::atomic_bool& cancel) {
    QElapsedTimer timer;
    timer.start();
    QByteArray bytes;
    while (true) {
        bytes.append(process.readAllStandardOutput());
        process.readAllStandardError();
        if (cancel.load() || timer.elapsed() > kFormatTimeoutMs || bytes.size() > kMaxOutput) {
            process.kill();
            process.waitForFinished(kStartTimeoutMs);
            return {};
        }
        if (process.state() == QProcess::NotRunning) {
            break;
        }
        process.waitForReadyRead(kProcessPollMs);
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        return {};
    }
    return bytes;
}

CleanupResult runRuff(const QString& root, const QStringList& arguments, const QString& before,
                      const std::atomic_bool& cancel) {
    if (cancel.load() || before.size() > kMaxDocumentCharacters) {
        return {};
    }
    const QString ruff = findProgram(QStringLiteral("ruff"), virtualEnvBinDirs(root));
    if (ruff.isEmpty()) {
        return {CleanupStatus::Unavailable};
    }
    QProcess process;
    process.setWorkingDirectory(root);
    process.start(ruff, arguments);
    if (!process.waitForStarted(kStartTimeoutMs)) {
        return {};
    }
    process.write(before.toUtf8());
    process.closeWriteChannel();
    const auto output = ruffOutput(process, cancel);
    if (!output) {
        return {};
    }
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    const auto after = normalizeLineBreaks(decoder(*output));
    if (decoder.hasError() || after.contains(QChar::Null) || after.size() > kMaxDocumentCharacters) {
        return {};
    }
    if (after == before) {
        return {CleanupStatus::Success};
    }
    auto edit = minimalEdit(before, after);
    if (edit.newText.size() > kMaxEditCharacters || before.size() - after.size() + edit.newText.size() > kMaxEditCharacters
        || edit.range.end.line - edit.range.start.line > kMaxEditLines || edit.newText.count(u'\n') > kMaxEditLines) {
        return {};
    }
    return {CleanupStatus::Success, std::move(edit)};
}

// 尋找工具、轉碼、等候子程序及計算最小差異都在背景執行。
// Discover tools, transcode, wait for the child and calculate the minimal edit on a worker.
void runRuffOnBuffer(QObject* owner, const RefactorIntegration::Hooks& hooks, CodeEditor* editor, const QString& title,
                     const QStringList& arguments, const std::function<void(CleanupStatus)>& done) {
    const auto root = hooks.projectRoot();
    const auto work = [root, arguments, text = editor->currentText()](const std::atomic_bool& cancel) {
        return runRuff(root, arguments, text, cancel);
    };
    const auto ready = [document = RefactorDocument(editor), root, project = hooks.projectRoot, done](
                           const CleanupResult& result, bool cancelled) {
        if (cancelled || !document.current() || document.editor->isReadOnly() || root != project()) {
            return;
        }
        if (result.edit) {
            document.editor->applyTextEdits({*result.edit});
        }
        done(result.status);
    };
    refactorTask(owner, hooks.fileIndex, title, work, ready).observe(editor);
}

}  // namespace

void RefactorIntegration::addCodeActions(QMenu* code) {
    const auto add = [this, code](const QString& text, const QKeySequence& keys, const std::function<void()>& slot) {
        QAction* action = code->addAction(text);
        action->setShortcut(keys);
        connect(action, &QAction::triggered, this, slot);
    };
    code->addSeparator();
    add(tr("Optimize Imports"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_O), [this] { optimizeImports(hooks_.currentEditor()); });
    add(tr("Reformat File…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_L), [this] { reformatDialog(); });
    add(tr("Build Project"), QKeySequence(Qt::CTRL | Qt::Key_F9), [this] { buildProject(); });
    add(tr("Inspect Code…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_I), [this] { inspectCode(); });
    add(tr("Run Inspection…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_I), [this] { pickInspection(false); });
    add(tr("Configure Current File Analysis…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_H),
        [this] { pickInspection(true); });
    code->addSeparator();
    add(tr("Generate…"), QKeySequence(Qt::ALT | Qt::Key_Insert), [this] {
        auto* menu = new QMenu(window_);
        connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
        menu->addAction(tr("Override Methods…"), this, [this] { generateMethods(false); });
        menu->addAction(tr("Implement Methods…"), this, [this] { generateMethods(true); });
        CodeEditor* editor = hooks_.currentEditor();
        menu->popup(editor ? editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()) : QCursor::pos());
    });
    add(tr("Override Methods…"), QKeySequence(Qt::CTRL | Qt::Key_O), [this] { generateMethods(false); });
    add(tr("Implement Methods…"), QKeySequence(Qt::CTRL | Qt::Key_I), [this] { generateMethods(true); });
}

void RefactorIntegration::optimizeImports(CodeEditor* editor, const std::function<void()>& done) {
    if (!editor || editor->languageId() != QStringLiteral("python")) {
        emit message(tr("Optimize Imports works on Python files"));
        return;
    }
    // I 排序，F401 移除未用的匯入。找不到 Ruff 時才詢問語言伺服器。
    // I sorts imports and F401 removes unused ones. Ask the language server only if Ruff is unavailable.
    const QStringList arguments = {QStringLiteral("check"), QStringLiteral("--fix-only"), QStringLiteral("--select"),
                                   QStringLiteral("I,F401"), QStringLiteral("--stdin-filename"), editor->filePath(),
                                   QStringLiteral("-")};
    runRuffOnBuffer(this, hooks_, editor, tr("Optimize Imports"), arguments, [this, editor, done](CleanupStatus status) {
        if (status == CleanupStatus::Unavailable) {
            optimizeWithServer(editor, done);
            return;
        }
        const bool ok = status == CleanupStatus::Success;
        emit message(ok ? tr("Imports optimized") : tr("ruff could not optimize the imports"));
        if (ok && done) {
            done();
        }
    });
}

void RefactorIntegration::optimizeWithServer(CodeEditor* editor, const std::function<void()>& done) {
    auto* lsp = hooks_.lspFor ? hooks_.lspFor(editor) : nullptr;
    if (!lsp || !hooks_.applyEdits) {
        emit message(tr("Optimize Imports needs ruff or a language server that organizes imports"));
        return;
    }
    const RefactorDocument document(editor);
    const auto root = hooks_.projectRoot();
    lsp->requestOrganizeImports([this, guard = QPointer(this), document, root, done](const WorkspaceEdits& edits) {
        if (!guard || !document.current() || hooks_.projectRoot() != root) {
            return;
        }
        if (edits.isEmpty()) {
            emit message(tr("Optimize Imports needs ruff or a language server that organizes imports"));
            return;
        }
        hooks_.applyEdits(edits, [this, guard, document, root, done](bool applied) {
            if (!guard || !applied || !document.editor || document.editor->filePath() != document.path
                || hooks_.projectRoot() != root) {
                return;
            }
            emit message(tr("Imports optimized"));
            if (done) {
                done();
            }
        });
    });
}

void RefactorIntegration::reformatDialog() {
    auto* editor = hooks_.currentEditor();
    if (!editor) {
        return;
    }
    auto* dialog = new QDialog(window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Reformat File: %1").arg(editor->displayName()));
    auto* wholeFile = new QRadioButton(tr("Whole file"), dialog);
    auto* selection = new QRadioButton(tr("Selected text"), dialog);
    auto* optimize = new QCheckBox(tr("Optimize imports"), dialog);
    selection->setEnabled(editor->textCursor().hasSelection());
    (selection->isEnabled() ? selection : wholeFile)->setChecked(true);
    optimize->setEnabled(editor->languageId() == QStringLiteral("python"));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(wholeFile);
    layout->addWidget(selection);
    layout->addWidget(optimize);
    layout->addWidget(buttons);
    const RefactorDocument document(editor);
    connect(dialog, &QDialog::accepted, this, [this, document, selection, optimize, root = hooks_.projectRoot()] {
        if (!document.current() || root != hooks_.projectRoot()) {
            return;
        }
        const auto format = [this, document, onlySelection = selection->isChecked()] {
            if (!document.editor || document.editor->filePath() != document.path) {
                return;
            }
            if (onlySelection) {
                formatSelection(document.editor);
            } else if (auto* lsp = hooks_.lspFor ? hooks_.lspFor(document.editor) : nullptr) {
                lsp->format();
            }
        };
        if (optimize->isEnabled() && optimize->isChecked()) {
            optimizeImports(document.editor, format);
        } else {
            format();
        }
    });
    dialog->open();
}

void RefactorIntegration::formatSelection(CodeEditor* editor) {
    const QTextCursor cursor = editor->textCursor();
    const LspRange range{editor->lspPosition(cursor.selectionStart()), editor->lspPosition(cursor.selectionEnd())};
    const auto current = [document = RefactorDocument(editor), root = hooks_.projectRoot(), project = hooks_.projectRoot,
                          owner = QPointer(this)](const QList<LspTextEdit>& edits) {
        if (owner && document.current() && project() == root && !edits.isEmpty() && !document.editor->isReadOnly()) {
            document.editor->applyTextEdits(edits);
        }
    };
    auto* lsp = hooks_.lspFor ? hooks_.lspFor(editor) : nullptr;
    if (lsp && lsp->requestRangeFormatting(range, current)) {
        return;
    }
    if (editor->languageId() != QStringLiteral("python")) {
        emit message(tr("No formatter for a selection here"));
        return;
    }
    // ruff 的 --range 從 1 起算 / ruff's --range is 1-based.
    const QString span = QStringLiteral("%1:%2-%3:%4")
                             .arg(range.start.line + 1)
                             .arg(range.start.character + 1)
                             .arg(range.end.line + 1)
                             .arg(range.end.character + 1);
    const QStringList arguments{QStringLiteral("format"), QStringLiteral("--range"), span,
                                QStringLiteral("--stdin-filename"), editor->filePath(), QStringLiteral("-")};
    runRuffOnBuffer(this, hooks_, editor, tr("Selected text"), arguments, [this](CleanupStatus status) {
        if (status == CleanupStatus::Unavailable) {
            emit message(tr("No formatter for a selection here"));
        } else {
            emit message(status == CleanupStatus::Success ? tr("Selection reformatted") : tr("ruff could not format the selection"));
        }
    });
}

void RefactorIntegration::buildProject() {
    const auto root = hooks_.projectRoot();
    if (root.isEmpty()) {
        emit message(tr("Open a project first."));
        return;
    }
    const auto run = [this, guard = QPointer<RefactorIntegration>(this), root] {
        if (!guard || hooks_.projectRoot() != root) {
            return;
        }
        const auto layout = hooks_.fileIndex && hooks_.fileIndex->root() == root
                            ? hooks_.fileIndex->layout() : ProjectLayout(root, hooks_.excludedFolders());
        if (inspection_->startBuild(layout, hooks_.interpreter())) {
            emit message(tr("Building Python project…"));
        } else {
            emit message(tr("Choose a Python interpreter before building."));
        }
    };
    if (!hooks_.saveAll || hooks_.saveAll(run)) {
        run();
    }
}

void RefactorIntegration::inspectCode() {
    startInspection({}, nullptr);
}

void RefactorIntegration::startInspection(InspectionRequest request, CodeEditor* editor) {
    inspection_->stop();
    request.root = hooks_.projectRoot();
    const auto* rule = findInspectionRule(request.rule);
    if (editor) {
        if (editor->document()->characterCount() > kMaxDocumentCharacters) {
            emit message(tr("The current file is too large to inspect."));
            return;
        }
        if (rule && rule->tool == InspectionTool::Pyright && editor->document()->isModified()) {
            emit message(tr("Save this file before running a Pyright inspection."));
            return;
        }
        request.document = InspectionDocument{editor->filePath(), editor->currentText()};
        if (request.root.isEmpty()) {
            request.root = QFileInfo(editor->filePath()).absolutePath();
        }
    } else {
        if (request.root.isEmpty()) {
            emit message(tr("Open a project first."));
            return;
        }
        request.excluded = hooks_.excludedFolders();
        if (hooks_.fileIndex && hooks_.fileIndex->isReady()) {
            request.files = hooks_.fileIndex->files();
        }
    }
    const bool project = !editor && !rule;
    if (!rule || rule->tool == InspectionTool::Builtin) {
        request.python = hooks_.interpreter();
    }
    request.discoverTools = project || (rule && rule->tool != InspectionTool::Builtin);
    if (!inspection_->start(request)) {
        if (rule && rule->tool != InspectionTool::Builtin) {
            const QString tool = rule->tool == InspectionTool::Ruff ? QStringLiteral("Ruff") : QStringLiteral("Pyright");
            emit message(tr("Install %1 in the project environment or add it to PATH.").arg(tool));
        } else {
            emit message(tr("Choose a Python interpreter in Settings or install Ruff or Pyright for project inspection."));
        }
        return;
    }
    if (editor) {
        // 檢查的是編輯器內容快照。再次編輯或關閉分頁時立刻取消，避免用過期的座標跳轉。
        // Discard the snapshot on edits or tab closure so old coordinates cannot be published.
        inspectionEdited_ = connect(editor->document(), &QTextDocument::contentsChange, this,
                                    [this, editor, revision = editor->textRevision()] {
            if (editor->textRevision() != revision) {
                cancelInspection();
            }
        });
        inspectionClosed_ = connect(editor, &QObject::destroyed, this, &RefactorIntegration::cancelInspection);
    }
    emit message(editor ? tr("Inspecting the current file…") : tr("Inspecting the project…"));
}

}  // namespace je
