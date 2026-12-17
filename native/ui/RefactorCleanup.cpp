// RefactorIntegration 的程式碼整理：整理 import、排版對話框、Inspect Code，以及 Generate 的覆寫／實作方法。
// The clean-up part of RefactorIntegration: Optimize Imports, the Reformat File dialog, Inspect Code
// and Generate's Override / Implement Methods.

#include "ui/RefactorIntegration.h"

#include "core/CodeInspection.h"
#include "core/FileIndex.h"
#include "core/InspectionRules.h"
#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "syntax/PythonClassInfo.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/RefactorDialogs.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QMenu>
#include <QPointer>
#include <QProcess>
#include <QRadioButton>
#include <QSet>
#include <QTextBlock>
#include <QTextDocument>
#include <QVBoxLayout>

#include <memory>

namespace je {

namespace {

constexpr int kMaxDocumentCharacters = 1024 * 1024;

QString findTool(const QString& root, const QStringList& names) {
    for (const QString& name : names) {
        const QString path = findProgram(name, virtualEnvBinDirs(root));
        if (!path.isEmpty()) {
            return path;
        }
    }
    return {};
}

// 把 stdin 交給 ruff，結果用一次編輯換上（可以 Ctrl+Z）/ Pipe the buffer through ruff and swap the result in as one edit.
void runRuffOnBuffer(QObject* owner, const QString& ruff, const QStringList& arguments, CodeEditor* editor,
                     const std::function<void(bool)>& done) {
    auto* process = new QProcess(owner);
    const QPointer<CodeEditor> guard(editor);
    const QString before = editor->currentText();
    QObject::connect(process, &QProcess::finished, owner, [process, guard, before, done](int exitCode) {
        process->deleteLater();
        const QString after = normalizeLineBreaks(QString::fromUtf8(process->readAllStandardOutput()));
        const bool ok = exitCode == 0 && guard != nullptr && !after.isEmpty() && guard->currentText() == before;
        if (ok && after != before) {
            guard->applyTextEdits({minimalEdit(before, after)});
        }
        done(ok);
    });
    process->start(ruff, arguments);
    process->write(before.toUtf8());
    process->closeWriteChannel();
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
        QMenu menu(window_);
        menu.addAction(tr("Override Methods…"), this, [this] { generateMethods(false); });
        menu.addAction(tr("Implement Methods…"), this, [this] { generateMethods(true); });
        CodeEditor* editor = hooks_.currentEditor();
        menu.exec(editor != nullptr ? editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()) : QCursor::pos());
    });
    add(tr("Override Methods…"), QKeySequence(Qt::CTRL | Qt::Key_O), [this] { generateMethods(false); });
    add(tr("Implement Methods…"), QKeySequence(Qt::CTRL | Qt::Key_I), [this] { generateMethods(true); });
}

void RefactorIntegration::optimizeImports(CodeEditor* editor, const std::function<void()>& done) {
    if (editor == nullptr || editor->languageId() != QStringLiteral("python")) {
        emit message(tr("Optimize Imports works on Python files"));
        return;
    }
    // PyCharm 的 Optimize Imports 會排序並拿掉沒用到的 import；ruff 的 I 與 F401 正好是這兩件事。
    // 伺服器的 source.organizeImports 通常只排序，所以只在沒有 ruff 時才用
    // PyCharm's Optimize Imports sorts and removes unused imports, which ruff's I and F401 do; a
    // server's source.organizeImports usually only sorts, so it is used only when ruff is missing.
    if (!findTool(hooks_.projectRoot(), {QStringLiteral("ruff")}).isEmpty()) {
        optimizeWithRuff(editor, done);
        return;
    }
    EditorLsp* lsp = hooks_.lspFor(editor);
    if (lsp == nullptr) {
        emit message(tr("Optimize Imports needs ruff or a language server that organizes imports"));
        return;
    }
    lsp->requestOrganizeImports([this, done](const QHash<QString, QList<LspTextEdit>>& edits) {
        if (edits.isEmpty()) {
            emit message(tr("Optimize Imports needs ruff or a language server that organizes imports"));
            return;
        }
        hooks_.applyEdits(edits);
        emit message(tr("Imports optimized"));
        if (done) {
            done();
        }
    });
}

void RefactorIntegration::optimizeWithRuff(CodeEditor* editor, const std::function<void()>& done) {
    const QString ruff = findTool(hooks_.projectRoot(), {QStringLiteral("ruff")});
    if (ruff.isEmpty()) {
        emit message(tr("Optimize Imports needs ruff or a language server that organizes imports"));
        return;
    }
    // I：排序 import；F401：拿掉沒用到的 import，和 PyCharm 的 Optimize Imports 相同
    // I sorts imports and F401 removes unused ones, like PyCharm's Optimize Imports.
    const QStringList arguments = {QStringLiteral("check"), QStringLiteral("--fix-only"), QStringLiteral("--select"),
                                   QStringLiteral("I,F401"), QStringLiteral("--stdin-filename"), editor->filePath(),
                                   QStringLiteral("-")};
    runRuffOnBuffer(this, ruff, arguments, editor, [this, done](bool ok) {
        emit message(ok ? tr("Imports optimized") : tr("ruff could not optimize the imports"));
        if (ok && done) {
            done();
        }
    });
}

void RefactorIntegration::reformatDialog() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    QDialog dialog(window_);
    dialog.setWindowTitle(tr("Reformat File: %1").arg(editor->displayName()));
    auto* wholeFile = new QRadioButton(tr("Whole file"), &dialog);
    auto* selection = new QRadioButton(tr("Selected text"), &dialog);
    auto* optimize = new QCheckBox(tr("Optimize imports"), &dialog);
    selection->setEnabled(editor->textCursor().hasSelection());
    (selection->isEnabled() ? selection : wholeFile)->setChecked(true);
    optimize->setEnabled(editor->languageId() == QStringLiteral("python"));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto* layout = new QVBoxLayout(&dialog);
    for (QWidget* widget : {static_cast<QWidget*>(wholeFile), static_cast<QWidget*>(selection), static_cast<QWidget*>(optimize)}) {
        layout->addWidget(widget);
    }
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QPointer<CodeEditor> guard(editor);
    const bool onlySelection = selection->isChecked();
    const auto format = [this, guard, onlySelection] {
        if (guard == nullptr) {
            return;
        }
        if (onlySelection) {
            formatSelection(guard);
        } else if (EditorLsp* lsp = hooks_.lspFor(guard)) {
            lsp->format();
        }
    };
    if (optimize->isEnabled() && optimize->isChecked()) {
        optimizeImports(editor, format);
    } else {
        format();
    }
}

void RefactorIntegration::formatSelection(CodeEditor* editor) {
    const QTextCursor cursor = editor->textCursor();
    const LspRange range{editor->lspPosition(cursor.selectionStart()), editor->lspPosition(cursor.selectionEnd())};
    const QPointer<CodeEditor> guard(editor);
    EditorLsp* lsp = hooks_.lspFor(editor);
    if (lsp != nullptr && lsp->requestRangeFormatting(range, [guard](const QList<LspTextEdit>& edits) {
            if (guard != nullptr && !edits.isEmpty()) {
                guard->applyTextEdits(edits);
            }
        })) {
        return;
    }
    const QString ruff = findTool(hooks_.projectRoot(), {QStringLiteral("ruff")});
    if (ruff.isEmpty() || editor->languageId() != QStringLiteral("python")) {
        emit message(tr("No formatter for a selection here"));
        return;
    }
    // ruff 的 --range 從 1 起算 / ruff's --range is 1-based.
    const QString span = QStringLiteral("%1:%2-%3:%4")
                             .arg(range.start.line + 1)
                             .arg(range.start.character + 1)
                             .arg(range.end.line + 1)
                             .arg(range.end.character + 1);
    runRuffOnBuffer(this, ruff,
                    {QStringLiteral("format"), QStringLiteral("--range"), span, QStringLiteral("--stdin-filename"),
                     editor->filePath(), QStringLiteral("-")},
                    editor, [this](bool ok) { emit message(ok ? tr("Selection reformatted") : tr("ruff could not format the selection")); });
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
    if (project || (rule && rule->tool == InspectionTool::Ruff)) {
        request.ruff = findTool(request.root, {QStringLiteral("ruff")});
    }
    if (project || (rule && rule->tool == InspectionTool::Pyright)) {
        request.pyright = findTool(request.root, {QStringLiteral("basedpyright"), QStringLiteral("pyright")});
    }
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

void RefactorIntegration::generateMethods(bool implement) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || editor->languageId() != QStringLiteral("python")) {
        emit message(tr("Generate works on Python classes"));
        return;
    }
    collectBaseMethods(editor, implement);
}

void RefactorIntegration::collectBaseMethods(CodeEditor* editor, bool implement) {
    const QString text = editor->currentText();
    const std::optional<ClassInfo> cls = pythonClassAt(text, editor->textCursor().blockNumber());
    if (!cls || cls->bases.isEmpty()) {
        emit message(tr("Put the caret inside a class that has base classes"));
        return;
    }
    // 每個基底類別各問一次定義，全部回來後才開對話框
    // Ask for each base class's definition, and open the dialog once all have answered.
    auto found = std::make_shared<BaseMethods>();
    auto pending = std::make_shared<int>(static_cast<int>(cls->bases.size()));
    const QPointer<CodeEditor> guard(editor);
    const int classLine = cls->line;
    QSet<QString> existing;
    for (const MethodInfo& method : cls->methods) {
        existing.insert(method.name);
    }
    const auto done = [this, guard, found, pending, classLine, existing, implement] {
        if (--*pending == 0 && guard != nullptr) {
            chooseMethods(guard, classLine, filterMethods(*found, existing, implement), implement);
        }
    };
    for (const QString& base : cls->bases) {
        requestBaseMethods(editor, cls->line, base, found, done);
    }
}

void RefactorIntegration::requestBaseMethods(CodeEditor* editor, int classLine, const QString& base,
                                             const std::shared_ptr<BaseMethods>& found, const std::function<void()>& done) {
    const QString text = editor->currentText();
    const QString simple = base.section(u'.', -1);
    const auto fromSameFile = [found, text, simple] {
        if (const std::optional<ClassInfo> local = pythonClassNamed(text, simple)) {
            for (const MethodInfo& method : local->methods) {
                found->append({local->name, method});
            }
        }
    };
    const QTextBlock header = editor->document()->findBlockByNumber(classLine);
    const qsizetype at = header.text().indexOf(base);
    EditorLsp* lsp = hooks_.lspFor(editor);
    if (lsp == nullptr || at < 0) {
        fromSameFile();
        done();
        return;
    }
    // 問的是名稱最後一段的定義，例如 abc.ABC 的 ABC / Ask about the last part of the name, ABC in abc.ABC.
    const int position = header.position() + static_cast<int>(at + base.size() - simple.size());
    lsp->requestDefinition(position, [this, found, fromSameFile, done](const QList<LspLocation>& locations) {
        if (locations.isEmpty()) {
            fromSameFile();
        }
        for (const LspLocation& location : locations) {
            if (const std::optional<ClassInfo> info = pythonClassAt(currentText(location.path), location.range.start.line)) {
                for (const MethodInfo& method : info->methods) {
                    found->append({info->name, method});
                }
            }
        }
        done();
    });
}

QList<std::pair<QString, MethodInfo>> RefactorIntegration::filterMethods(const BaseMethods& found, QSet<QString> seen,
                                                                         bool implement) {
    // 已經有的、名稱改編的私有方法不列；實作只列抽象方法 / Skip existing and name-mangled ones; Implement lists abstract ones.
    QList<std::pair<QString, MethodInfo>> offered;
    for (const auto& [owner, method] : found) {
        const bool mangled = method.name.startsWith(QStringLiteral("__")) && !method.name.endsWith(QStringLiteral("__"));
        if (seen.contains(method.name) || mangled || (implement && !method.isAbstract)) {
            continue;
        }
        seen.insert(method.name);
        offered.append({owner, method});
    }
    return offered;
}

void RefactorIntegration::chooseMethods(CodeEditor* editor, int classLine, const QList<std::pair<QString, MethodInfo>>& offered,
                                        bool implement) {
    if (offered.isEmpty()) {
        emit message(implement ? tr("No abstract methods to implement") : tr("No methods to override"));
        return;
    }
    MethodChooserDialog dialog(implement ? tr("Select Methods to Implement") : tr("Select Methods to Override"), offered,
                               implement, window_);
    if (dialog.exec() == QDialog::Accepted && !dialog.chosen().isEmpty()) {
        insertMethods(editor, classLine, dialog.chosen(), implement);
    }
}

void RefactorIntegration::insertMethods(CodeEditor* editor, int classLine, const QList<MethodInfo>& methods, bool implement) {
    const std::optional<ClassInfo> cls = pythonClassAt(editor->currentText(), classLine);
    if (!cls) {
        return;
    }
    QString indent = cls->bodyIndent;
    if (indent.isEmpty()) {
        const QString header = editor->document()->findBlockByNumber(cls->line).text();
        indent = header.left(header.indexOf(QStringLiteral("class"))) + QString(CodeEditor::kIndentWidth, u' ');
    }
    QString text;
    for (const MethodInfo& method : methods) {
        text += u'\n' + pythonMethodStub(method, indent, implement, CodeEditor::kIndentWidth);
    }
    text.chop(1);
    // 加在類別本體最後一行之後 / Append after the last line of the class body.
    const QTextBlock last = editor->document()->findBlockByNumber(cls->endLine);
    const LspPosition end{cls->endLine, static_cast<int>(last.text().size())};
    editor->applyTextEdits({{{end, end}, u'\n' + text}});
    emit message(tr("Generated %n method(s)", nullptr, static_cast<int>(methods.size())));
}

}  // namespace je
