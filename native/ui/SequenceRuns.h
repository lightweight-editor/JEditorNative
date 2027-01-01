#pragma once

#include "core/SequencePackage.h"
#include "core/SequenceRule.h"

#include <QMap>
#include <QObject>
#include <QPointer>
#include <functional>

class QWidget;
class QDialog;
class QLabel;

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
    SequenceLink link;
    QSet<QString> selected;
    int counterexample = 0;
    SequenceCounterexamples recentFailures;
    int fullSession = 0;
    QString fullTree;
    QString directory;
    QString root;
    QString projectNode(const QString& node) const;
    SequencePlan projectOrder() const;
    bool contains(const SequencePlan& plan) const;
    QMap<QString, QString> nodeMap() const;
};

class SequenceRuns final : public QObject {
    Q_OBJECT

public:
    explicit SequenceRuns(TestsPanel* panel);
    static bool supports(const TestConsole* console);
    void open(TestConsole* console, int reportIndex);
    bool openTrial(int session);
    void reset();
    void starting(TestConsole* console);
    void ended(TestConsole* console);
    void closed(TestConsole* console);
    bool available(const SequenceSample& sample) const;
    bool current(int session, const QString& tree) const;
    bool busy() const { return active_.trial.session != 0; }
    int activeSession() const { return active_.trial.session; }
    const QList<SequenceSample>& history() const { return history_; }
    SequenceSample sample(int session) const;
    QList<SequenceSample> reports() const;
    bool run(const SequenceSample& source, const SequencePlan& plan, const SequenceLink& link = {});
    bool runFull(const SequenceSample& source);
    SequenceReview review(const SequenceRule& rule, const QString& tree) const;
    SequenceTrial failureForReturn(const SequenceRule& rule, const QString& tree) const;
    QString project() const;
    QList<int> observations(const SourceRef& source, const QString& criterion) const;
    QString observation(int session) const;
    bool prepare(QWidget* parent, const HandoffPackage& source, const QString& criterion);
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
    void debug(const SequenceSample& sample, const SequencePlan& plan);
    bool debugAvailable() const;

signals:
    void draftRequested(int session, const QString& text, bool split);
    void changed();
    void started();
    void settled(int session);
    void fullSettled(int session, bool passed);
    void invalidated(int session);
    void projectReset();

private:
    SequenceSample read(TestConsole* console) const;
    enum class Purpose { Trial, FullConfiguration };
    bool begin(SequenceSample source, SequencePlan plan, SequenceLink link, Purpose purpose);
    void recordFull(const SequenceSample& finished);
    void rememberCounterexamples(SequenceSample& finished);
    void verify(const QString& tree);
    void launchDebug(QDialog* view, const SequenceSample& source, const SequencePlan& plan, int step, int line, QLabel* notice);
    void finish(const QString& tree);
    TestsPanel* panel_;
    QPointer<CaseSequenceDialog> dialog_;
    QList<SequenceSample> history_;
    SequenceSample active_;
    Purpose purpose_ = Purpose::Trial;
};

}  // namespace je
