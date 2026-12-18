#include "ui/RefactorIntegration.h"

#include "core/BackgroundTasks.h"
#include "core/ConsoleProcess.h"
#include "core/FileIndex.h"
#include "core/Packages.h"
#include "core/RefactorPlan.h"
#include "syntax/DocumentMirror.h"
#include "syntax/PythonPackage.h"
#include "ui/CodeEditor.h"
#include "ui/RefactorDialogs.h"
#include "ui/RefactorTask.h"

#include <QDir>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QMessageBox>
#include <QStandardPaths>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kMaxOpenEdit = 128 * 1024;
constexpr int kMaxOpenLines = 4000;

bool converting(const RefactorRequest& request) {
    return request.kind == QStringLiteral("to_package") || request.kind == QStringLiteral("to_module");
}

struct OpenBuffer {
    QPointer<CodeEditor> editor;
    int revision;
};

bool touches(const RefactorOperation& operation, const QString& key) {
    const auto source = pathKey(operation.path);
    if (source == key || (operation.tree && key.startsWith(source + u'/'))) {
        return true;
    }
    const auto target = pathKey(operation.target);
    return !target.isEmpty() && (target == key || (operation.tree && key.startsWith(target + u'/')));
}

}  // namespace

struct RefactorIntegration::Refactoring {
    RefactorRequest request;
    RefactorResult result;
    QString title;
    bool alwaysPreview = false;
    QHash<QString, OpenBuffer> open;
    QMetaObject::Connection project;
    QMetaObject::Connection opening;
    quint64 analysis = 0;
    std::shared_ptr<std::atomic_bool> cancelled = std::make_shared<std::atomic_bool>(false);

    ~Refactoring() {
        QObject::disconnect(project);
        QObject::disconnect(opening);
    }

    bool affects(const QString& key) const {
        if (pathKey(request.path) == key) {
            return true;
        }
        for (const auto& op : result.operations) {
            if (touches(op, key)) {
                return true;
            }
        }
        return false;
    }
};

RefactorIntegration::Job RefactorIntegration::capture(RefactorRequest request, const QString& title, bool alwaysPreview) {
    auto job = std::make_shared<Refactoring>();
    job->request = std::move(request);
    job->title = title;
    job->alwaysPreview = alwaysPreview;
    auto open = hooks_.editors ? hooks_.editors() : QList<CodeEditor*>{};
    if (hooks_.editorForPath) {
        if (auto* source = hooks_.editorForPath(job->request.path)) {
            open.append(source);
        }
    }
    for (auto* editor : std::as_const(open)) {
        job->open.insert(pathKey(editor->filePath()), {editor, editor->textRevision()});
    }
    const std::weak_ptr<Refactoring> weak = job;
    if (hooks_.fileIndex) {
        job->project = connect(hooks_.fileIndex, &FileIndex::projectChanged, this, [weak] {
            if (const auto active = weak.lock()) {
                active->cancelled->store(true);
                BackgroundTasks::instance().cancel(active->analysis);
            }
        });
    }
    job->opening = connect(this, &RefactorIntegration::fileOpening, this, [weak](const QString& path) {
        if (const auto active = weak.lock(); active && active->affects(pathKey(path))) {
            active->cancelled->store(true);
        }
    });
    return job;
}

bool RefactorIntegration::current(const Job& job) const {
    if (job->cancelled->load() || (hooks_.projectRoot && hooks_.projectRoot() != job->request.root)) {
        return false;
    }
    // 比對分頁身分及文字版本。語法上色與捲動畫面不會使背景結果失效。
    // Recheck tab identity and text version. Highlighting and scrolling do not invalidate a plan.
    const auto check = [&](const QString& path) {
        const auto key = pathKey(path);
        const auto before = job->open.constFind(key);
        const auto* editor = hooks_.editorForPath ? hooks_.editorForPath(path) : nullptr;
        if (before == job->open.cend()) {
            return editor == nullptr;
        }
        return editor && before->editor == editor && pathKey(editor->filePath()) == key && !editor->isReadOnly()
               && !editor->isSaving() && !editor->isLoading() && !editor->document()->isModified()
               && editor->textRevision() == before->revision;
    };
    if (!check(job->request.path)) {
        return false;
    }
    for (const auto& op : job->result.operations) {
        if (!check(op.path) || (!op.target.isEmpty() && !check(op.target))) {
            return false;
        }
        if (op.tree) {
            for (auto it = job->open.cbegin(); it != job->open.cend(); ++it) {
                if (touches(op, it.key()) && (!it->editor || pathKey(it->editor->filePath()) != it.key()
                                                || !check(it->editor->filePath()))) {
                    return false;
                }
            }
        }
    }
    return true;
}

void RefactorIntegration::runRope(RefactorRequest request, const QString& title, bool alwaysPreview) {
    if (request.path.isEmpty() || request.root.isEmpty()) {
        emit message(tr("Open a Python file inside a project first"));
        return;
    }
    if (hooks_.excludedFolders) {
        request.extra.insert("excluded", QJsonArray::fromStringList(hooks_.excludedFolders()));
    }
    const auto job = capture(std::move(request), title, alwaysPreview);
    const auto resume = [guard = QPointer<RefactorIntegration>(this), job] {
        if (guard) {
            guard->dispatch(job);
        }
    };
    // 透過原要求續跑，不在儲存結束後重讀當前游標或作用中的分頁。
    // Resume the original request after saves. A new selection or tab is not the requested target.
    if (!hooks_.saveAll || hooks_.saveAll(resume)) {
        resume();
    }
}

void RefactorIntegration::dispatch(const Job& job) {
    if (!current(job)) {
        emit message(tr("The file changed. Run the refactoring again."));
        return;
    }
    emit message(tr("%1…").arg(job->title));
    if (converting(job->request)) {
        auto* watcher = new QFutureWatcher<RefactorResult>(this);
        const auto stop = [cancel = job->cancelled] { cancel->store(true); };
        job->analysis = BackgroundTasks::instance().watch(watcher, job->title, stop);
        connect(this, &QObject::destroyed, watcher, stop);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, job] {
            job->analysis = 0;
            watcher->deleteLater();
            if (!job->cancelled->load()) {
                onRopeResult(job, watcher->result());
            }
        });
        watcher->setFuture(QtConcurrent::run([request = job->request, cancel = job->cancelled] {
            return moduleConversion(request, *cancel);
        }));
        return;
    }
    job->analysis = runner_->run(hooks_.interpreter(), job->request, this, [this, job](const RefactorResult& result) {
        job->analysis = 0;
        onRopeResult(job, result);
    });
}

void RefactorIntegration::onRopeResult(const Job& job, const RefactorResult& result) {
    job->result = result;
    if (!current(job)) {
        emit message(tr("The file changed. Run the refactoring again."));
        return;
    }
    if (result.missingModule == QStringLiteral("rope")) {
        offerRopeInstall(job);
        return;
    }
    if (!result.error.isEmpty()) {
        emit log(result.error);
        emit message(tr("Cannot perform the refactoring:\n%1").arg(result.error.section(u'\n', 0, 0)));
        return;
    }
    if (job->request.kind == QStringLiteral("type_at")) {
        showMigration(job);
        return;
    }
    if (job->request.kind == QStringLiteral("signature")) {
        showSignature(job);
        return;
    }
    if (result.operations.isEmpty()) {
        emit message(tr("Nothing to change"));
        return;
    }
    if (converting(job->request) && result.operations.first().kind != RefactorOperation::Kind::Write) {
        applyResult(job);
        return;
    }
    if (!job->alwaysPreview && result.operations.size() == 1
        && result.operations.first().kind == RefactorOperation::Kind::Write
        && job->open.contains(pathKey(result.operations.first().path))) {
        applyResult(job);
        return;
    }
    auto* preview = new RefactorPreviewDialog(result, job->request.root, window_);
    preview->setAttribute(Qt::WA_DeleteOnClose);
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, preview, &QDialog::reject);
    }
    connect(preview, &QDialog::accepted, this, [this, job] { applyResult(job); });
    preview->open();
}

void RefactorIntegration::showMigration(const Job& job) {
    const auto& data = job->result.data;
    auto* dialog = new TypeMigrationDialog(data.value("name").toString(), data.value("type").toString(), window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, dialog, &QDialog::reject);
    }
    connect(dialog, &QDialog::accepted, this, [this, job, dialog] {
        if (!current(job)) {
            emit message(tr("The file changed. Run the refactoring again."));
            return;
        }
        auto request = job->request;
        request.kind = QStringLiteral("migrate_type");
        request.name = dialog->replacement();
        request.extra.insert("related", dialog->updateRelated());
        runRope(request, job->title, true);
    });
    dialog->open();
}

void RefactorIntegration::showSignature(const Job& job) {
    const auto arguments = job->result.data.value("arguments").toArray();
    QList<SignatureParameter> parameters;
    for (int i = 0; i < arguments.size(); ++i) {
        const auto argument = arguments[i].toArray();
        if (argument.size() != 2) {
            emit message(tr("Invalid refactoring operation."));
            return;
        }
        parameters.append({i, argument.at(0).toString(), argument.at(1).toString(), {}});
    }
    auto* dialog = new ChangeSignatureDialog(job->result.data.value("name").toString(), parameters, window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, dialog, &QDialog::reject);
    }
    connect(dialog, &QDialog::accepted, this, [this, job, dialog, count = static_cast<int>(parameters.size())] {
        if (!current(job)) {
            emit message(tr("The file changed. Run the refactoring again."));
            return;
        }
        auto request = job->request;
        request.kind = QStringLiteral("change_signature");
        request.extra.insert("changers", signatureChangers(count, dialog->parameters()));
        runRope(request, job->title, true);
    });
    dialog->open();
}

void RefactorIntegration::applyResult(const Job& job) {
    if (!current(job)) {
        emit message(tr("The file changed. Run the refactoring again."));
        return;
    }
    auto* watcher = new QFutureWatcher<RefactorCommit>(this);
    const auto cancel = job->cancelled;
    const auto stop = [cancel] { cancel->store(true); };
    RefactorPlan plan{job->request.root, job->request.path, job->result};
    for (auto it = job->open.cbegin(); it != job->open.cend(); ++it) {
        if (auto* editor = it->editor.data(); editor && job->affects(it.key())) {
            plan.buffers.insert(it.key(), editor->currentText());
            connect(editor->mirror(), &DocumentMirror::changed, watcher, stop);
            connect(editor->mirror(), &DocumentMirror::reset, watcher, stop);
            connect(editor, &QObject::destroyed, watcher, stop);
            connect(editor, &CodeEditor::pathChanged, watcher, stop);
        }
    }
    // 限制整批分頁編輯，包含刪除的文字。行數差已由工作執行緒計算。
    // Bound the whole batch of open-buffer edits, including deletions. The worker counted the lines.
    qsizetype characters = 0;
    int lines = 0;
    for (const auto& op : plan.changes.operations) {
        if (op.kind != RefactorOperation::Kind::Write || !plan.buffers.contains(pathKey(op.path))) {
            continue;
        }
        characters += op.edit.newText.size() + qMax<qsizetype>(0, op.before.size() - op.text.size());
        lines += op.edit.range.end.line - op.edit.range.start.line + qMax(0, op.linesAfter - op.linesBefore);
        if (characters > kMaxOpenEdit || lines > kMaxOpenLines) {
            watcher->deleteLater();
            emit message(tr("Close the large file before applying this refactoring: %1").arg(op.path));
            return;
        }
    }
    connect(watcher, &QObject::destroyed, stop);
    BackgroundTasks::instance().watch(watcher, job->title, stop);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, job, watcher] {
        const auto result = watcher->result();
        watcher->deleteLater();
        finishRefactoring(job, result);
    });
    watcher->setFuture(QtConcurrent::run([plan, cancel] { return commitRefactoring(plan, *cancel); }));
}

void RefactorIntegration::finishRefactoring(const Job& job, const RefactorCommit& commit) {
    using State = RefactorCommit::State;
    if (commit.state != State::Applied) {
        if (commit.state == State::Partial) {
            emit message(tr("Could not roll back every change. Check the files before retrying."));
        } else if (commit.state == State::Cancelled) {
            emit message(tr("Refactoring stopped."));
        } else {
            emit message(tr("Cannot apply the preview. Check for changes or conflicts in %1.").arg(commit.path));
        }
        return;
    }
    if (!current(job)) {
        // 計畫提交與回呼之間也可能發生編輯。只還原仍符合剛才寫入版本的檔案。
        // An edit can arrive between commit and callback. Roll back only the versions just written.
        auto* watcher = new QFutureWatcher<bool>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
            watcher->deleteLater();
            emit message(watcher->result() ? tr("The file changed. Run the refactoring again.")
                                           : tr("Could not roll back every change. Check the files before retrying."));
        });
        watcher->setFuture(QtConcurrent::run(revertRefactoring, commit));
        return;
    }
    for (const auto& op : job->result.operations) {
        if (op.kind == RefactorOperation::Kind::Write && op.before != op.text) {
            if (auto* editor = job->open.value(pathKey(op.path)).editor.data()) {
                editor->applyTextEdits({op.edit});
            }
        }
    }
    for (const auto& op : job->result.operations) {
        if (op.kind == RefactorOperation::Kind::Move && hooks_.pathRenamed) {
            hooks_.pathRenamed(op.path, op.target);
        }
    }
    emit message(job->result.description.isEmpty() ? job->title : job->result.description);
}

void RefactorIntegration::offerRopeInstall(const Job& job) {
    const QString python = hooks_.interpreter();
    const auto prompt = tr("Refactorings need the rope package, which is not installed for\n%1\n\nInstall it now?")
                            .arg(QDir::toNativeSeparators(python));
    auto* dialog = new QMessageBox(QMessageBox::Question, job->title, prompt, QMessageBox::Yes | QMessageBox::No, window_);
    dialog->setTextFormat(Qt::PlainText);
    dialog->setDefaultButton(QMessageBox::No);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, dialog, &QDialog::reject);
    }
    connect(dialog, &QMessageBox::finished, this, [this, job, python](int answer) {
        if (answer != QMessageBox::Yes || !current(job) || python != hooks_.interpreter()) {
            return;
        }
        const auto discover = [python](const std::atomic_bool& stop) {
            if (stop.load()) {
                return QStringList{};
            }
            return preferredPackageCommand(python, {QStringLiteral("install"), QStringLiteral("rope")}, interpreterHasPip(python),
                                  QStandardPaths::findExecutable(QStringLiteral("uv")));
        };
        const auto ready = [this, job, python](const QStringList& command, bool cancelled) {
            if (!cancelled && !command.isEmpty() && current(job) && python == hooks_.interpreter()) {
                installRope(job, command);
            }
        };
        refactorTask(this, hooks_.fileIndex, tr("Install rope"), discover, ready);
    });
    dialog->open();
}

void RefactorIntegration::installRope(const Job& job, const QStringList& command) {
    auto* process = new ConsoleProcess({command.first(), command.mid(1), {}, QProcessEnvironment::systemEnvironment()}, this);
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, process, &ConsoleProcess::stop);
    }
    const auto id = BackgroundTasks::instance().start(process, tr("Install rope"), [process] { process->stop(); });
    connect(process, &ConsoleProcess::received, this, [this](const QList<ConsoleSpan>& spans) {
        for (const auto& span : spans) {
            emit log(span.text);
        }
    });
    connect(process, &ConsoleProcess::finished, this, [this, process, job, id, python = hooks_.interpreter()](int code, bool crashed) {
        BackgroundTasks::instance().finish(id);
        process->deleteLater();
        if (job->cancelled->load() || python != hooks_.interpreter()) {
            return;
        }
        if (code != 0 || crashed) {
            emit message(tr("Installing rope failed. See the Log panel for details."));
        } else {
            dispatch(job);
        }
    });
    emit log(tr("Installing rope: %1").arg(command.join(u' ')));
}

}  // namespace je
