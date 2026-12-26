#include "ui/ReplaceJob.h"

#include "core/BackgroundTasks.h"
#include "core/LspTypes.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"

#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

namespace je {

ReplaceJob::ReplaceJob(QObject* parent) : QObject(parent) {}

ReplaceJob::~ReplaceJob() {
    cancel();
}

void ReplaceJob::start(QList<ReplaceTarget> targets, ReplacementSpec spec, Lookup lookup) {
    Q_ASSERT(!id_);
    targets_ = std::move(targets);
    spec_ = std::move(spec);
    lookup_ = std::move(lookup);
    begin(tr("Replace in Files"));
}

void ReplaceJob::startWorkspace(const WorkspaceEdits& edits, const QList<CodeEditor*>& open, Lookup lookup) {
    Q_ASSERT(!id_);
    lookup_ = std::move(lookup);
    QHash<QString, CodeEditor*> byPath;
    for (auto* editor : open) {
        byPath.insert(pathKey(editor->filePath()), editor);
    }
    targets_.reserve(edits.size());
    for (auto it = edits.cbegin(); it != edits.cend(); ++it) {
        if (it.value().isEmpty()) {
            continue;
        }
        CodeEditor* editor = byPath.value(pathKey(it.key()));
        targets_.append({it.key(), {}, editor, editor ? editor->textRevision() : -1, it.value()});
    }
    begin(tr("Apply workspace changes"));
}

void ReplaceJob::begin(const QString& title) {
    id_ = BackgroundTasks::instance().start(this, title, [this] { cancel(); });
    BackgroundTasks::instance().update(id_, 0, static_cast<int>(targets_.size()));
    QMetaObject::invokeMethod(this, &ReplaceJob::prepareNext, Qt::QueuedConnection);
}

void ReplaceJob::cancel() {
    cancel_->store(true);
}

void ReplaceJob::openingFile(const QString& path) {
    const QString key = pathKey(path);
    opening_.insert(key);
    if (opened_ && key == pathKey(targets_.at(current_).path)) {
        opened_->store(true);
    }
}

void ReplaceJob::checkOpenFiles() {
    if (opened_ && lookup_ && lookup_(targets_.at(current_).path)) {
        opened_->store(true);
    }
}

bool ReplaceJob::isCurrent(const ReplaceTarget& target) const {
    CodeEditor* editor = lookup_ ? lookup_(target.path) : nullptr;
    if (target.disk()) {
        return !editor && (opening_.isEmpty() || !opening_.contains(pathKey(target.path)));
    }
    return editor && editor == target.editor && !editor->isReadOnly() && !editor->isSaving() && !editor->isLoading()
           && editor->textRevision() == target.revision;
}

void ReplaceJob::prepareNext() {
    if (cancel_->load() || current_ >= targets_.size()) {
        BackgroundTasks::instance().finish(id_);
        emit finished(replaced_, skipped_, cancel_->load());
        return;
    }
    const auto& target = targets_.at(current_);
    if (!isCurrent(target)) {
        advance(0);
        return;
    }
    const QString buffer = target.editor ? target.editor->currentText() : QString();
    auto* watcher = new QFutureWatcher<PreparedReplacement>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        apply(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(
        [path = target.path, version = target.diskVersion, disk = target.disk(), edits = target.edits,
         buffer, spec = spec_, cancel = cancel_] {
            if (!edits.isEmpty()) {
                return prepareWorkspaceReplacement(path, disk ? std::nullopt : std::make_optional(buffer), edits, *cancel);
            }
            return prepareReplacement(path, version, buffer, spec, *cancel);
        }));
}

void ReplaceJob::apply(const PreparedReplacement& result) {
    const auto& target = targets_.at(current_);
    if (cancel_->load() || !result.count || !isCurrent(target)) {
        advance(0);
        return;
    }
    if (!target.disk()) {
        if (result.documentVersion >= 0) {
            const auto* lsp = target.editor->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly);
            if (!lsp || result.documentVersion != lsp->documentVersion()) {
                advance(0);
                return;
            }
        }
        // 單一修改保留游標與局部復原範圍，大量修改只套用一次背景算好的結果。
        // Preserve the caret for one edit. Apply a prepared bulk change as one undo block.
        if (target.edits.size() == 1) {
            target.editor->applyTextEdits(target.edits);
        } else {
            target.editor->replaceAllText(result.text);
        }
        advance(result.count);
        return;
    }
    // 寫檔期間若開啟同一路徑，提交前捨棄暫存檔 / If the file opens while writing, discard the staged save.
    opened_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, count = result.count, path = target.path, save = SavedText{result.original, result.bytes}] {
        watcher->deleteLater();
        opened_.reset();
        if (watcher->result()) {
            emit written(path, {save});
        }
        advance(watcher->result() ? count : 0);
    });
    watcher->setFuture(QtConcurrent::run([path = target.path, version = result.diskVersion,
                                          bytes = result.bytes, cancel = cancel_, opened = opened_] {
        return commitReplacement(path, version, bytes, *cancel, *opened);
    }));
}

void ReplaceJob::advance(int count) {
    if (!count && !cancel_->load()) {
        skipped_.append(targets_.at(current_).path);
    }
    replaced_ += count;
    ++current_;
    BackgroundTasks::instance().update(id_, current_, static_cast<int>(targets_.size()));
    QMetaObject::invokeMethod(this, &ReplaceJob::prepareNext, Qt::QueuedConnection);
}

}  // namespace je
