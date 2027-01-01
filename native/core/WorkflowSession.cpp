#include "core/WorkflowSession.h"

#include "core/WorkerPools.h"
#include "core/WorkflowTask.h"

#include <QPointer>
#include <algorithm>

namespace je {

namespace {

QThreadPool* progressPool() {
    static auto* pool = createWorkerPool(1, QThread::InheritPriority, PendingWork::Finish);
    return pool;
}

struct Opened {
    WorkflowRun run;
    QString error = {};
    bool writable = false;
};

}  // namespace

WorkflowSession::WorkflowSession(QString config, QString project, QObject* parent)
    : QObject(parent), config_(std::move(config)), project_(std::move(project)) {}

WorkflowSession::~WorkflowSession() {
    clear();
}

bool WorkflowSession::active() const {
    return owner_ && !busy_ && !retry_ && results_.isEmpty() && run_.status == WorkflowStatus::Active;
}

bool WorkflowSession::authorized(const QString& run, const QString& attempt) const {
    return active() && run == run_.id && permits_.contains(attempt);
}

void WorkflowSession::create(const WorkflowDefinition& plan, const QByteArray& digest, const QString& tree, Done done) {
    if (tree.isEmpty() || !handoffFormat::validTree(tree)) return done(false);
    auto run = WorkflowRun::start(project_, plan, digest);
    run.initialTree = tree;
    load(std::move(run), true, std::move(done));
}

void WorkflowSession::open(const QString& id, Done done) {
    WorkflowRun request;
    request.id = id;
    load(std::move(request), false, std::move(done));
}

void WorkflowSession::load(WorkflowRun run, bool create, Done done) {
    if (busy_ || file_ || run.id.isEmpty()) return done(false);
    busy_ = true;
    file_ = std::make_shared<WorkflowRunFile>(config_, project_, run.id);
    workflowTask(this, [file = file_, run = std::move(run), create] {
        Opened opened{run};
        opened.error = create ? file->create(opened.run) : file->open(opened.run);
        opened.writable = file->writable();
        return opened;
    }, [this, done = std::move(done)](Opened opened) {
        if (opened.error.isEmpty()) {
            run_ = std::move(opened.run);
            owner_ = opened.writable;
        } else {
            clear();
        }
        finish(opened.error, done);
    }, progressPool());
    emit changed();
}

void WorkflowSession::clear() {
    if (file_) progressPool()->start([file = std::move(file_)]() mutable { file.reset(); });
    run_ = {};
    owner_ = false;
    permits_.clear();
    observed_.clear();
    retry_.reset();
    results_.clear();
}

bool WorkflowSession::release() {
    if (busy_ || retry_ || !permits_.isEmpty() || !results_.isEmpty()) return false;
    clear();
    emit changed();
    return true;
}

void WorkflowSession::remove(Done done) {
    if (!owner_ || busy_ || retry_ || !permits_.isEmpty() || !results_.isEmpty()) return done(false);
    busy_ = true;
    workflowTask(this, [file = file_] { return file->remove(); }, [this, done = std::move(done)](const QString& error) {
        if (error.isEmpty()) clear();
        finish(error, done);
    }, progressPool());
    emit changed();
}

void WorkflowSession::prepare(const WorkflowDefinition& plan, const QString& step, WorkflowAction action,
                              const WorkflowSample& sample, Prepared done) {
    if (!active() || run_.pending()) return done({});
    auto next = run_;
    const auto key = next.prepare(plan, step, action, sample);
    if (key.isEmpty()) return done({});
    const auto reserve = next.pending();
    write(std::move(next), false, [this, key, reserve, done = std::move(done)](bool ok) {
        if (ok && reserve) permits_.insert(key);
        done(ok ? key : QString());
    });
}

void WorkflowSession::settle(const QString& run, const QString& attempt, const WorkflowResult& result) {
    if (!owner_ || run != run_.id || result.outcome == WorkflowOutcome::Pending) return;
    const auto& attempts = retry_ ? retry_->attempts : run_.attempts;
    const auto entry = std::find_if(attempts.cbegin(), attempts.cend(), [&](const auto& item) { return item.id == attempt; });
    if (entry == attempts.cend()) return;
    const bool recovery = entry->result.outcome == WorkflowOutcome::Pending && result.outcome == WorkflowOutcome::Unverified;
    if (!permits_.contains(attempt) && !observed_.contains(attempt) && !recovery) return;
    auto candidate = *entry;
    candidate.result = result;
    if (!validAttempt(candidate)) return;
    // 記住本次視窗已收到的回報，以便發現矛盾。重開後不能再靠舊回呼更改進度。
    // Only reports from a live permission can contradict each other. Reopening drops that authority.
    if (permits_.remove(attempt)) observed_.insert(attempt);
    if (results_.contains(attempt) && results_.value(attempt) != result)
        results_[attempt] = {WorkflowOutcome::Unverified};
    else results_.insert(attempt, result);
    drain();
}

void WorkflowSession::drain() {
    if (busy_ || retry_ || results_.isEmpty()) return;
    auto next = run_;
    bool changed = false;
    for (auto it = results_.cbegin(); it != results_.cend(); ++it) {
        const auto outcome = next.record(it.key(), it.value());
        if (outcome == WorkflowRecording::Stored || outcome == WorkflowRecording::Conflict) changed = true;
    }
    results_.clear();
    if (changed) write(std::move(next), true, {});
}

void WorkflowSession::setStatus(WorkflowStatus status, Done done) {
    auto next = run_;
    if (busy_ || !owner_ || retry_ || !next.setStatus(status)) return done(false);
    write(std::move(next), false, std::move(done));
}

void WorkflowSession::accept(const WorkflowDefinition& plan, const WorkflowSample& sample, Done done) {
    auto next = run_;
    if (!active() || !next.accept(plan, sample)) return done(false);
    write(std::move(next), false, std::move(done));
}

void WorkflowSession::retry() {
    if (busy_ || !retry_) return;
    write(*retry_, true, {});
}

void WorkflowSession::write(WorkflowRun next, bool result, Done done) {
    busy_ = true;
    workflowTask(this, [file = file_, next] { return file->save(next); },
                 [this, next, result, done = std::move(done)](const QString& error) {
        if (error.isEmpty()) {
            run_ = next;
            retry_.reset();
        } else if (result) {
            retry_ = next;
        }
        finish(error, done);
    }, progressPool());
    emit changed();
}

void WorkflowSession::finish(const QString& error, Done done) {
    busy_ = false;
    QPointer guard(this);
    if (!error.isEmpty()) emit problem(error);
    if (guard && done) done(error.isEmpty());
    if (!guard) return;
    drain();
    if (guard) emit changed();
}

}  // namespace je
