#pragma once

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"

#include <QFutureWatcher>
#include <QtConcurrentRun>

#include <atomic>
#include <memory>
#include <type_traits>

namespace je {

/// 編輯中的文件以分頁、路徑及文字版本識別。/ A tab, path and text revision identify an editor snapshot.
struct RefactorDocument {
    QPointer<CodeEditor> editor;
    QString path;
    int revision;

    explicit RefactorDocument(CodeEditor* source)
        : editor(source), path(source->filePath()), revision(source->textRevision()) {}

    bool current() const {
        return editor && editor->filePath() == path && editor->textRevision() == revision
               && !editor->isSaving() && !editor->isLoading();
    }
};

struct RefactorTask {
    QFutureWatcherBase* watcher;
    std::function<void()> stop;

    void observe(CodeEditor* editor) const {
        QObject::connect(editor->mirror(), &DocumentMirror::changed, watcher, stop);
        QObject::connect(editor->mirror(), &DocumentMirror::reset, watcher, stop);
        QObject::connect(editor, &CodeEditor::pathChanged, watcher, stop);
        QObject::connect(editor, &QObject::destroyed, watcher, stop);
    }
};

/// 工作只取得快照和取消旗標。完成回呼在發起工作的物件所在執行緒執行。
/// Workers receive snapshots and a cancellation flag. Completion runs on the owner's thread.
template<class Work, class Finish>
RefactorTask refactorTask(QObject* owner, FileIndex* project, const QString& title, Work work, Finish finish) {
    using Result = std::invoke_result_t<Work, const std::atomic_bool&>;
    auto* watcher = new QFutureWatcher<Result>(owner);
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    const auto stop = [cancel] { cancel->store(true); };
    BackgroundTasks::instance().watch(watcher, title, stop);
    QObject::connect(owner, &QObject::destroyed, watcher, stop);
    if (project) {
        QObject::connect(project, &FileIndex::projectChanged, watcher, stop);
    }
    QObject::connect(watcher, &QFutureWatcherBase::finished, owner, [watcher, cancel, finish = std::move(finish)] {
        watcher->deleteLater();
        finish(watcher->result(), cancel->load());
    });
    watcher->setFuture(QtConcurrent::run([work = std::move(work), cancel] { return work(*cancel); }));
    return {watcher, stop};
}

}  // namespace je
