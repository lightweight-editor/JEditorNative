#include "ui/RefactorIntegration.h"

#include "core/CodeInspection.h"
#include "core/Packages.h"
#include "ui/CodeEditor.h"
#include "ui/RefactorDialogs.h"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

namespace je {

namespace {

constexpr char kRopeModule[] = "rope";

// 單一檔案、就地修改的重構不必預覽，和 PyCharm 一樣直接套用（可以 Ctrl+Z）
// A refactoring that changes only the current file in place needs no preview, as in PyCharm;
// Ctrl+Z undoes it.
bool needsPreview(const RefactorResult& result) {
    if (result.operations.size() > 1) {
        return true;
    }
    return !result.operations.isEmpty() && result.operations.first().kind != RefactorOperation::Kind::Write;
}

}  // namespace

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
        emit message(tr("Inspection finished: %n problem(s)", nullptr, count));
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
    // rope 用 Python 字串的位置（碼位），編輯器是 UTF-16 / rope counts code points; the editor counts UTF-16 units.
    const QTextCursor cursor = editor->textCursor();
    const QString& text = editor->currentText();
    request.path = editor->filePath();
    request.start = codePointOffset(text, cursor.selectionStart());
    request.end = codePointOffset(text, cursor.selectionEnd());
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
    bool accepted = false;
    const QString name = QInputDialog::getText(window_, title, tr("Name:"), QLineEdit::Normal, suggestion, &accepted).trimmed();
    if (!accepted || name.isEmpty()) {
        return;
    }
    RefactorRequest request = requestAtCaret(kind);
    request.name = name;
    runRope(request, title, false);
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
    RefactorRequest query = requestAtCaret(QStringLiteral("signature"));
    if (query.path.isEmpty() || !hooks_.saveAll()) {
        return;
    }
    // 先問 rope 現在的參數，再開對話框 / Ask rope for the current parameters first, then open the dialog.
    runner_->run(hooks_.interpreter(), query, this, [this, query](const RefactorResult& result) {
        if (!result.missingModule.isEmpty()) {
            offerRopeInstall(query, tr("Change Signature"), true);
            return;
        }
        if (!result.error.isEmpty()) {
            QMessageBox::warning(window_, tr("Change Signature"), result.error);
            return;
        }
        const QJsonArray arguments = result.data.value("arguments").toArray();
        QList<SignatureParameter> parameters;
        for (int i = 0; i < arguments.size(); ++i) {
            const QJsonArray argument = arguments[i].toArray();
            parameters.append({i, argument.at(0).toString(), argument.at(1).toString(), QString()});
        }
        ChangeSignatureDialog dialog(result.data.value("name").toString(), parameters, window_);
        if (dialog.exec() != QDialog::Accepted) {
            return;
        }
        RefactorRequest request = query;
        request.kind = QStringLiteral("change_signature");
        request.extra.insert("changers", signatureChangers(static_cast<int>(parameters.size()), dialog.parameters()));
        runRope(request, tr("Change Signature"), true);
    });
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

void RefactorIntegration::runRope(RefactorRequest request, const QString& title, bool alwaysPreview) {
    if (request.path.isEmpty() || request.root.isEmpty()) {
        emit message(tr("Open a Python file inside a project first"));
        return;
    }
    // rope 讀的是磁碟上的檔案，所以先存檔 / rope reads the files on disk, so save first.
    if (!hooks_.saveAll()) {
        return;
    }
    emit message(tr("%1…").arg(title));
    runner_->run(hooks_.interpreter(), request, this, [this, request, title, alwaysPreview](const RefactorResult& result) {
        onRopeResult(request, result, title, alwaysPreview);
    });
}

void RefactorIntegration::onRopeResult(const RefactorRequest& request, const RefactorResult& result, const QString& title,
                                       bool alwaysPreview) {
    if (result.missingModule == QLatin1StringView(kRopeModule)) {
        offerRopeInstall(request, title, alwaysPreview);
        return;
    }
    if (!result.error.isEmpty()) {
        emit log(result.error);
        QMessageBox::warning(window_, title, tr("Cannot perform the refactoring:\n%1").arg(result.error.section(u'\n', 0, 0)));
        return;
    }
    if (result.operations.isEmpty()) {
        emit message(tr("Nothing to change"));
        return;
    }
    if (alwaysPreview || needsPreview(result)) {
        RefactorPreviewDialog preview(result, [this](const QString& path) { return currentText(path); }, request.root, window_);
        if (preview.exec() != QDialog::Accepted) {
            return;
        }
    }
    const auto original = result.data.value("original");
    if (original.isString() && original.toString() != currentText(request.path)) {
        emit message(tr("The file changed. Run the refactoring again."));
        return;
    }
    applyResult(result);
    emit message(result.description.isEmpty() ? title : result.description);
}

void RefactorIntegration::applyResult(const RefactorResult& result) {
    // 依 rope 給的順序套用；開著的檔案走編輯器（一次復原一步），其他直接寫檔
    // Apply in rope's order; open files go through their editor (one undo step each), others are written.
    for (const RefactorOperation& operation : result.operations) {
        switch (operation.kind) {
        case RefactorOperation::Kind::Write: {
            const QString before = currentText(operation.path);
            if (before != operation.text) {
                hooks_.applyEdits({{operation.path, {minimalEdit(before, operation.text)}}});
            }
            break;
        }
        case RefactorOperation::Kind::Create: {
            QSaveFile file(operation.path);
            if (file.open(QIODevice::WriteOnly)) {
                file.write(operation.text.toUtf8());
                file.commit();
            }
            break;
        }
        case RefactorOperation::Kind::MakeDirectory:
            QDir().mkpath(operation.path);
            break;
        case RefactorOperation::Kind::Move:
            QDir().mkpath(QFileInfo(operation.target).absolutePath());
            if (QDir().rename(operation.path, operation.target)) {
                hooks_.pathRenamed(QFileInfo(operation.path).absoluteFilePath(), QFileInfo(operation.target).absoluteFilePath());
            }
            break;
        case RefactorOperation::Kind::Remove:
            if (QFile::moveToTrash(operation.path)) {
                hooks_.pathDeleted(operation.path);
            }
            break;
        }
    }
}

void RefactorIntegration::offerRopeInstall(const RefactorRequest& request, const QString& title, bool alwaysPreview) {
    const QString python = hooks_.interpreter();
    if (QMessageBox::question(window_, title,
                              tr("Refactorings need the rope package, which is not installed for\n%1\n\nInstall it now?")
                                  .arg(QDir::toNativeSeparators(python)))
        != QMessageBox::Yes) {
        return;
    }
    // uv 建的虛擬環境沒有 pip：這時改用 uv / A venv made by uv has no pip: then uv installs it.
    const QStringList command = packageCommand(python, {QStringLiteral("install"), QLatin1StringView(kRopeModule)},
                                               interpreterHasPip(python), QStandardPaths::findExecutable(QStringLiteral("uv")));
    auto* process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::readyReadStandardOutput, this,
            [this, process] { emit log(QString::fromUtf8(process->readAllStandardOutput())); });
    connect(process, &QProcess::finished, this, [this, process, request, title, alwaysPreview](int exitCode) {
        process->deleteLater();
        if (exitCode != 0) {
            QMessageBox::warning(window_, title, tr("Installing rope failed. See the Log panel for details."));
            return;
        }
        runRope(request, title, alwaysPreview);
    });
    emit log(tr("Installing rope: %1").arg(command.join(u' ')));
    process->start(command.first(), command.mid(1));
}

}  // namespace je
