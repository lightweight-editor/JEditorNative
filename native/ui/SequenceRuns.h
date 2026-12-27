#pragma once

#include "core/SequenceTrial.h"

#include <QMap>
#include <QObject>
#include <QPointer>
#include <functional>

namespace je {

class CaseSequenceDialog;
class TestConsole;
class TestsPanel;

struct SequenceSample {
    QPointer<TestConsole> console;
    int configuration = 0;
    QString title;
    SequenceTrial trial;
    bool pinned = false;
};

class SequenceRuns final : public QObject {
    Q_OBJECT

public:
    explicit SequenceRuns(TestsPanel* panel);
    void open(TestConsole* console, int reportIndex);
    void reset();
    void ended(TestConsole* console);
    void closed(TestConsole* console);
    bool available(const SequenceSample& sample) const;
    bool current(int session, const QString& tree) const;
    bool busy() const { return active_.trial.session != 0; }
    const QList<SequenceSample>& history() const { return history_; }
    SequenceSample sample(int session) const;
    QList<SequenceSample> reports() const;
    bool run(const SequenceSample& source, const SequencePlan& plan, const QString& origin = {}, bool variant = false);
    bool pin(int session);
    void remove(int session);
    void stop();
    QString options(const SequenceSample& source) const;
    QString summary(const SequenceSample& source, bool includeNodes, bool observed, const QString& expected,
                    bool includeOrder = true, bool includeTarget = true) const;
    std::function<QStringList(int)> referencedBy;
    QStringList references(int session) const;
    void locate(const SequenceSample& sample, const QString& path, int line);
    void showResult(const SequenceSample& sample, int row);
    void debug(const SequenceSample& sample, const SequencePlan& plan, const QString& path, int line);
    bool debugAvailable() const;

signals:
    void draftRequested(int session, const QString& text, bool split);
    void changed();
    void started();
    void settled(int session);
    void invalidated(int session);

private:
    SequenceSample read(TestConsole* console) const;
    void verify(const QString& tree);
    void finish(const QString& tree);
    TestsPanel* panel_;
    QPointer<CaseSequenceDialog> dialog_;
    QList<SequenceSample> history_;
    SequenceSample active_;
};

}  // namespace je
