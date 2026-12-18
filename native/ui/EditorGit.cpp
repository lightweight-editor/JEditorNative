#include "ui/EditorGit.h"

#include "core/GitRepository.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"

#include <QFutureWatcher>
#include <QApplicationStatic>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrentRun>

namespace je {

namespace {

// Myers 的工作記憶體隨差異數量增加，多分頁同時更新時共用一條工作執行緒。
// 隨 QApplication 一起銷毀，避免在行程結束時等待已被終止的執行緒而卡住。
// Share one comparison worker across tabs to bound the memory used by Myers traces after a checkout.
// Destroyed with QApplication, so process exit never waits for worker threads Windows has already ended.
struct DiffPool final : QThreadPool {
    DiffPool() { setMaxThreadCount(1); }
};

Q_APPLICATION_STATIC(DiffPool, diffPoolInstance)

QThreadPool* diffPool() {
    return diffPoolInstance();
}

constexpr int kMaxMarkerCharacters = 2 * 1024 * 1024;
constexpr int kMaxMarkerLines = 100000;

}  // namespace

EditorGit::EditorGit(CodeEditor* editor, GitRepository* repository)
    : QObject(editor), editor_(editor), repository_(repository), diffTimer_(new QTimer(this)) {
    diffTimer_->setSingleShot(true);
    diffTimer_->setInterval(kDiffDelayMs);
    connect(diffTimer_, &QTimer::timeout, this, &EditorGit::recompute);
    const auto changed = [this] {
        ++textVersion_;
        diffTimer_->start();
    };
    connect(editor_->mirror(), &DocumentMirror::changed, this, changed);
    connect(editor_->mirror(), &DocumentMirror::reset, this, changed);
    connect(editor_, &CodeEditor::saved, this, [this](const QString& path) {
        if (repository_ != nullptr) {
            repository_->scheduleRefresh();
        }
        if (path != basePath_) {
            fetchBase();
        }
    });
    connect(editor_, &CodeEditor::pathChanged, this, &EditorGit::fetchBase);
    connect(repository_, &GitRepository::headChanged, this, &EditorGit::fetchBase);
    connect(repository_, &GitRepository::rootChanged, this, &EditorGit::fetchBase);
    fetchBase();
}

void EditorGit::fetchBase() {
    // 較晚發出的請求才算數：HEAD 連續移動時，舊的回應不能蓋掉新的
    // Only the latest request counts: when HEAD moves twice, an older answer must not win.
    const int generation = ++fetchGeneration_;
    basePath_ = editor_->filePath();
    hasBase_ = false;
    baseText_.clear();
    editor_->setLineChanges({});
    if (repository_ == nullptr || !repository_->isValid() || editor_->isPaged()) {
        return;
    }
    repository_->fetchHeadText(basePath_, this, [this, generation](bool ok, const QString& text) {
        if (generation != fetchGeneration_) {
            return;
        }
        hasBase_ = ok && text.size() <= kMaxMarkerCharacters;
        baseText_ = hasBase_ ? text : QString();
        recompute();
    });
}

void EditorGit::recompute() {
    if (!repository_ || !hasBase_ || editor_->isPaged() || editor_->isLoading() || editor_->currentText().size() > kMaxMarkerCharacters) {
        editor_->setLineChanges({});
        return;
    }
    if (comparing_) {
        rerun_ = true;
        return;
    }
    comparing_ = true;
    rerun_ = false;
    auto* watcher = new QFutureWatcher<QList<LineChange>>(this);
    connect(watcher, &QFutureWatcher<QList<LineChange>>::finished, this,
            [this, watcher, version = textVersion_, generation = fetchGeneration_] {
        watcher->deleteLater();
        comparing_ = false;
        if (repository_ && hasBase_ && generation == fetchGeneration_ && version == textVersion_ && editor_->filePath() == basePath_) {
            editor_->setLineChanges(watcher->result());
        }
        if (rerun_ && !diffTimer_->isActive()) {
            recompute();
        }
    });
    watcher->setFuture(QtConcurrent::run(diffPool(), [base = baseText_, current = editor_->currentText()] {
        if (base.count(u'\n') >= kMaxMarkerLines || current.count(u'\n') >= kMaxMarkerLines) {
            return QList<LineChange>{};
        }
        return diffLines(base.split(u'\n'), current.split(u'\n'), kMaxDifferences);
    }));
}

}  // namespace je
