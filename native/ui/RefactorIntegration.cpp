#include "ui/RefactorIntegration.h"

#include "core/CodeInspection.h"
#include "core/FileIndex.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/RefactorDialogs.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>

namespace je {

RefactorIntegration::RefactorIntegration(QWidget* window, Hooks hooks)
    : QObject(window), window_(window), hooks_(std::move(hooks)), runner_(new RefactorRunner(this)),
      inspection_(new InspectionRunner(this)) {
    connect(inspection_, &InspectionRunner::runningChanged, this, [this](bool running) {
        if (!running) {
            disconnect(inspectionEdited_);
            disconnect(inspectionClosed_);
        }
        emit inspectionRunning(running);
    });
    connect(inspection_, &InspectionRunner::finished, this, [this](const ProblemsByFile& problems, const QStringList& errors) {
        for (const QString& error : errors) {
            emit log(error);
        }
        int count = 0;
        for (const QList<Diagnostic>& list : problems) {
            count += static_cast<int>(list.size());
        }
        if (inspection_->isBuild()) {
            emit message(errors.value(0, tr("Python build failed.")));
        } else {
            emit message(tr("Inspection finished: %n problem(s)", nullptr, count));
        }
        hooks_.showInspection(problems, errors);
    });
}

RefactorIntegration::~RefactorIntegration() = default;

void RefactorIntegration::addRefactorActions(QMenu* refactor) {
    // PyCharm 的預設快捷鍵 / PyCharm's default shortcuts.
    const auto add = [this, refactor](const QString& text, const QKeySequence& keys, const std::function<void()>& slot) {
        QAction* action = refactor->addAction(text);
        action->setShortcut(keys);
        connect(action, &QAction::triggered, this, slot);
    };
    refactor->addSeparator();
    add(tr("Change Signature…"), QKeySequence(Qt::CTRL | Qt::Key_F6), [this] { changeSignature(); });
    add(tr("Type Migration…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F6), [this] {
        const auto* editor = hooks_.currentEditor();
        if (editor && editor->languageId() == QStringLiteral("python")) {
            runRope(requestAtCaret(QStringLiteral("type_at")), tr("Type Migration"), true);
        } else {
            emit message(tr("Refactorings work on Python files"));
        }
    });
    add(tr("In-place Refactoring Options…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_O), [this] { showOptions(); });
    add(tr("Move…"), QKeySequence(Qt::Key_F6), [this] { moveSymbol(); });
    const auto methodAction = [&](const QString& label, const QString& kind) {
        add(label + QStringLiteral("…"), {}, [this, label, kind] {
            CodeEditor* editor = hooks_.currentEditor();
            if (!editor || editor->languageId() != QStringLiteral("python")) {
                emit message(tr("Refactorings work on Python files"));
                return;
            }
            runRope(requestAtCaret(kind), label, true);
        });
    };
    methodAction(tr("Pull Members Up"), QStringLiteral("pull_up"));
    methodAction(tr("Push Members Down"), QStringLiteral("push_down"));
    methodAction(tr("Make Function from Method"), QStringLiteral("make_function"));
    add(tr("Safe Delete…"), QKeySequence(Qt::ALT | Qt::Key_Delete), [this] { safeDelete(); });
    refactor->addSeparator();
    add(tr("Extract Method…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_M),
        [this] { extract(QStringLiteral("extract_method"), tr("Extract Method"), QStringLiteral("extracted")); });
    add(tr("Introduce Variable…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_V),
        [this] { extract(QStringLiteral("extract_variable"), tr("Introduce Variable"), QStringLiteral("value")); });
    add(tr("Introduce Constant…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_C),
        [this] { extract(QStringLiteral("introduce_constant"), tr("Introduce Constant"), QStringLiteral("CONSTANT")); });
    add(tr("Introduce Field…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F),
        [this] { extract(QStringLiteral("introduce_field"), tr("Introduce Field"), QStringLiteral("field")); });
    add(tr("Introduce Parameter…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_P),
        [this] { extract(QStringLiteral("introduce_parameter"), tr("Introduce Parameter"), QStringLiteral("value")); });
    add(tr("Inline…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N), [this] { inlineSymbol(); });
}

RefactorRequest RefactorIntegration::requestAtCaret(const QString& kind) const {
    RefactorRequest request;
    request.kind = kind;
    request.root = hooks_.projectRoot();
    CodeEditor* editor = hooks_.currentEditor();
    if (!editor || editor->languageId() != QStringLiteral("python")) {
        return request;
    }
    const QTextCursor cursor = editor->textCursor();
    request.buffer = editor->currentText();
    request.path = editor->filePath();
    request.start = cursor.selectionStart();
    request.end = cursor.selectionEnd();
    return request;
}

void RefactorIntegration::extract(const QString& kind, const QString& title, const QString& suggestion) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || editor->languageId() != QStringLiteral("python")) {
        emit message(tr("Refactorings work on Python files"));
        return;
    }
    const bool parameter = kind == QStringLiteral("introduce_parameter");
    const bool needsSelection = kind != QStringLiteral("introduce_field") && !parameter;
    if (needsSelection && !editor->textCursor().hasSelection()) {
        emit message(tr("Select the code to extract first"));
        return;
    }
    for (auto* previous : editor->findChildren<ExtractionBar*>()) {
        previous->close();
    }
    auto* bar = new ExtractionBar(editor, title, suggestion, needsSelection);
    if (parameter) {
        bar->requirePreview();
    }
    connect(editor->mirror(), &DocumentMirror::changed, bar, &QWidget::close);
    connect(editor->mirror(), &DocumentMirror::reset, bar, &QWidget::close);
    connect(editor, &CodeEditor::pathChanged, bar, &QWidget::close);
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, bar, &QWidget::close);
    }
    connect(bar, &ExtractionBar::applyRequested, this,
            [this, editor, request = requestAtCaret(kind), revision = editor->textRevision(), title](
                const QString& name, bool similar, bool preview) mutable {
                if (editor->textRevision() != revision || editor->filePath() != request.path || hooks_.projectRoot() != request.root) {
                    emit message(tr("The file changed. Run the refactoring again."));
                    return;
                }
                request.name = name;
                request.extra.insert("similar", similar);
                runRope(std::move(request), title, preview);
            });
}

void RefactorIntegration::showOptions() {
    if (auto* editor = hooks_.currentEditor()) {
        for (auto* bar : editor->findChildren<ExtractionBar*>()) {
            if (!bar->isHidden()) {
                bar->toggleOptions();
                return;
            }
        }
    }
    emit message(tr("Start an extraction to change its options."));
}

void RefactorIntegration::inlineSymbol() {
    runRope(requestAtCaret(QStringLiteral("inline")), tr("Inline"), true);
}

void RefactorIntegration::changeSignature() {
    runRope(requestAtCaret(QStringLiteral("signature")), tr("Change Signature"), true);
}

void RefactorIntegration::moveSymbol() {
    auto request = requestAtCaret(QStringLiteral("move"));
    if (!request.path.isEmpty()) {
        chooseDestination(std::move(request));
    }
}

void RefactorIntegration::renameModule(const QString& path) {
    const QString oldName = QFileInfo(path).completeBaseName();
    auto* dialog = new QInputDialog(window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Rename Module"));
    dialog->setLabelText(tr("New module name (imports are updated):"));
    dialog->setTextValue(oldName);
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, dialog, &QDialog::reject);
    }
    connect(dialog, &QDialog::accepted, this, [this, dialog, path, oldName, root = hooks_.projectRoot()] {
        const QString name = dialog->textValue().trimmed();
        if (name.isEmpty() || name == oldName || root != hooks_.projectRoot()) {
            return;
        }
        RefactorRequest request{QStringLiteral("rename_module"), root, path, 0, 0, name, {}};
        runRope(std::move(request), tr("Rename Module"), true);
    });
    dialog->open();
}

void RefactorIntegration::moveModule(const QString& path) {
    chooseDestination({QStringLiteral("move"), hooks_.projectRoot(), path, -1, -1});
}

void RefactorIntegration::chooseDestination(RefactorRequest request) {
    const bool package = request.start < 0;
    const auto title = package ? tr("Move to Package") : tr("Move to Module");
    auto* dialog = new QFileDialog(window_, title, request.root);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(package ? QFileDialog::Directory : QFileDialog::ExistingFile);
    if (!package) {
        dialog->setNameFilter(tr("Python modules (*.py)"));
        if (auto* editor = hooks_.currentEditor()) {
            connect(editor->mirror(), &DocumentMirror::changed, dialog, &QDialog::reject);
            connect(editor->mirror(), &DocumentMirror::reset, dialog, &QDialog::reject);
            connect(editor, &CodeEditor::pathChanged, dialog, &QDialog::reject);
            connect(editor, &QObject::destroyed, dialog, &QDialog::reject);
        }
    }
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, dialog, &QDialog::reject);
    }
    connect(dialog, &QDialog::accepted, this, [this, request = std::move(request), dialog]() mutable {
        const QString destination = dialog->selectedFiles().value(0);
        if (!destination.isEmpty() && request.root == hooks_.projectRoot()) {
            request.extra.insert("destination", destination);
            runRope(std::move(request), tr("Move"), true);
        }
    });
    dialog->open();
}

}  // namespace je
