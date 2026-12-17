#include "ui/EditorGit.h"

#include "core/GitRepository.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"

#include <QTimer>

namespace je {

EditorGit::EditorGit(CodeEditor* editor, GitRepository* repository)
    : QObject(editor), editor_(editor), repository_(repository), diffTimer_(new QTimer(this)) {
    diffTimer_->setSingleShot(true);
    diffTimer_->setInterval(kDiffDelayMs);
    connect(diffTimer_, &QTimer::timeout, this, &EditorGit::recompute);
    connect(editor_->mirror(), &DocumentMirror::changed, diffTimer_, qOverload<>(&QTimer::start));
    connect(editor_->mirror(), &DocumentMirror::reset, diffTimer_, qOverload<>(&QTimer::start));
    connect(editor_, &CodeEditor::saved, this, [this](const QString& path) {
        if (repository_ != nullptr) {
            repository_->scheduleRefresh();
        }
        if (path != basePath_) {
            fetchBase();
        }
    });
    connect(repository_, &GitRepository::headChanged, this, &EditorGit::fetchBase);
    connect(repository_, &GitRepository::rootChanged, this, &EditorGit::fetchBase);
    fetchBase();
}

void EditorGit::fetchBase() {
    // 較晚發出的請求才算數：HEAD 連續移動時，舊的回應不能蓋掉新的
    // Only the latest request counts: when HEAD moves twice, an older answer must not win.
    const int generation = ++fetchGeneration_;
    basePath_ = editor_->filePath();
    if (repository_ == nullptr || !repository_->isValid()) {
        hasBase_ = false;
        baseLines_.clear();
        editor_->setLineChanges({});
        return;
    }
    repository_->fetchHeadText(basePath_, this, [this, generation](bool ok, const QString& text) {
        if (generation != fetchGeneration_) {
            return;
        }
        hasBase_ = ok;
        baseLines_ = ok ? text.split(u'\n') : QStringList();
        recompute();
    });
}

void EditorGit::recompute() {
    if (!hasBase_) {
        editor_->setLineChanges({});
        return;
    }
    editor_->setLineChanges(diffLines(baseLines_, editor_->currentText().split(u'\n'), kMaxDifferences));
}

}  // namespace je
