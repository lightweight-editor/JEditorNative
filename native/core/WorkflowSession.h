#pragma once

#include "core/WorkflowRunFile.h"

#include <QObject>
#include <functional>

namespace je {

class WorkflowSession final : public QObject {
    Q_OBJECT

public:
    using Done = std::function<void(bool)>;
    using Prepared = std::function<void(const QString&)>;

    WorkflowSession(QString config, QString project, QObject* parent = nullptr);
    ~WorkflowSession() override;
    const WorkflowRun& run() const { return run_; }
    bool busy() const { return busy_; }
    bool writable() const { return owner_; }
    bool needsSave() const { return retry_.has_value(); }
    bool active() const;
    bool authorized(const QString& run, const QString& attempt) const;

    void create(const WorkflowDefinition& plan, const QByteArray& digest, const QString& tree, Done done);
    void open(const QString& id, Done done);
    bool release();
    void remove(Done done);
    void prepare(const WorkflowDefinition& plan, const QString& step, WorkflowAction action,
                 const WorkflowSample& sample, Prepared done);
    void settle(const QString& run, const QString& attempt, const WorkflowResult& result);
    void setStatus(WorkflowStatus to, Done done);
    void accept(const WorkflowDefinition& plan, const WorkflowSample& sample, Done done);
    void retry();

signals:
    void changed();
    void problem(const QString& reason);

private:
    void load(WorkflowRun run, bool create, Done done);
    void write(WorkflowRun next, bool result, Done done);
    void finish(const QString& error, Done done);
    void drain();
    void clear();

    const QString config_;
    const QString project_;
    std::shared_ptr<WorkflowRunFile> file_;
    WorkflowRun run_;
    std::optional<WorkflowRun> retry_;
    QMap<QString, WorkflowResult> results_;
    QSet<QString> permits_;
    QSet<QString> observed_;
    bool owner_ = false;
    bool busy_ = false;
};

}  // namespace je
