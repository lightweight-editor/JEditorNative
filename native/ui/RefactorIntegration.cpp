#include "ui/RefactorIntegration.h"

#include "core/CodeInspection.h"
#include "core/FileIndex.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/RefactorDialogs.h"

#include <QDir>
#include <QFile>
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
    add(tr("Introduce Parameter…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_P), [this] { introduceParameter(); });
    add(tr("Inline…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N), [this] { inlineSymbol(); });
}

QString RefactorIntegration::currentText(const QString& path) const {
    if (CodeEditor* editor = hooks_.editorForPath(path)) {
        return editor->currentText();
    }
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? normalizeLineBreaks(QString::fromUtf8(file.readAll())) : QString();
}

RefactorRequest RefactorIntegration::requestAtCaret(const QString& kind) const {
    RefactorRequest request;
    request.kind = kind;
    request.root = hooks_.projectRoot();
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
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
    const bool needsSelection = kind != QStringLiteral("introduce_field");
    if (needsSelection && !editor->textCursor().hasSelection()) {
        emit message(tr("Select the code to extract first"));
        return;
    }
    for (auto* previous : editor->findChildren<ExtractionBar*>()) {
        previous->close();
    }
    auto* bar = new ExtractionBar(editor, title, suggestion, needsSelection);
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

void RefactorIntegration::introduceParameter() {
    bool accepted = false;
    const QString name =
        QInputDialog::getText(window_, tr("Introduce Parameter"), tr("Name:"), QLineEdit::Normal, QStringLiteral("value"), &accepted)
            .trimmed();
    if (accepted && !name.isEmpty()) {
        RefactorRequest request = requestAtCaret(QStringLiteral("introduce_parameter"));
        request.name = name;
        runRope(request, tr("Introduce Parameter"), true);
    }
}

void RefactorIntegration::inlineSymbol() {
    runRope(requestAtCaret(QStringLiteral("inline")), tr("Inline"), true);
}

void RefactorIntegration::changeSignature() {
    runRope(requestAtCaret(QStringLiteral("signature")), tr("Change Signature"), true);
}

void RefactorIntegration::moveSymbol() {
    RefactorRequest request = requestAtCaret(QStringLiteral("move"));
    if (request.path.isEmpty()) {
        return;
    }
    const QString destination =
        QFileDialog::getOpenFileName(window_, tr("Move to Module"), request.root, tr("Python modules (*.py)"));
    if (!destination.isEmpty()) {
        request.extra.insert("destination", destination);
        runRope(request, tr("Move"), true);
    }
}

void RefactorIntegration::renameModule(const QString& path) {
    const QFileInfo info(path);
    bool accepted = false;
    const QString name = QInputDialog::getText(window_, tr("Rename Module"), tr("New module name (imports are updated):"),
                                               QLineEdit::Normal, info.completeBaseName(), &accepted)
                             .trimmed();
    if (!accepted || name.isEmpty() || name == info.completeBaseName()) {
        return;
    }
    RefactorRequest request{QStringLiteral("rename_module"), hooks_.projectRoot(), path, 0, 0, name, {}};
    runRope(request, tr("Rename Module"), true);
}

void RefactorIntegration::moveModule(const QString& path) {
    const QString destination = QFileDialog::getExistingDirectory(window_, tr("Move to Package"), hooks_.projectRoot());
    if (destination.isEmpty()) {
        return;
    }
    RefactorRequest request{QStringLiteral("move"), hooks_.projectRoot(), path, -1, -1, QString(), {}};
    request.extra.insert("destination", destination);
    runRope(request, tr("Move"), true);
}

}  // namespace je
