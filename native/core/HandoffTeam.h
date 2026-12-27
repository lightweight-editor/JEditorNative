#pragma once

#include "core/AgentHandoff.h"
#include "core/AssignmentReview.h"
#include "core/HandoffImpact.h"
#include "core/SequenceRule.h"

#include <QHash>
#include <QSet>

namespace je {

enum class PartRole { Fix, Test, Review, Self };
enum class Opinion { Waiting, Agree, Revise, Unsure };
enum class ReviewState { Waiting, DifferentVersions, Disagree, Same, Missing };
enum class Resolution { Adopt, Return, Defer };

struct Reassignment {
    quint64 revision = 0;
    quint64 identity = 0;
    int part = -1;
    int source = 0;
    QString name;
    PartRole role = PartRole::Fix;
    bool whole = false;
    QSet<int> criteria;
};

struct PeerOpinion {
    Opinion opinion = Opinion::Waiting;
    QString tree;
    QString note;
    QString evidence;
    int receipt = 0;
};

struct PeerDecision {
    Resolution choice;
    QString tree;
    QString reason;
    QDateTime time;
    int revision;
};

struct HandoffPart {
    QString name;
    PartRole role = PartRole::Fix;
    QString goal;
    QSet<int> rows;
    QSet<int> detached;
    QSet<int> prerequisites;
    int receipt = 0;
    QString confirmed;
    QHash<int, PeerOpinion> votes;
    QHash<QString, QString> replacements;
    quint64 identity = 0;
    int localTests = 0;
    QStringList communicated;
    int scopeDelivery = 0;
    PartRole formerRole = PartRole::Fix;
    QHash<int, int> criterionIndex;

    // 本人暫代不解除複查限制 / Taking over a review must not turn it into an editing assignment.
    PartRole agentRole() const { return role == PartRole::Self ? formerRole : role; }
    QString target(const QString& id) const { return replacements.value(id, id); }
    int testKey() const { return localTests ? localTests : receipt; }
};

struct TeamChecks {
    bool integration = false;
    bool reproduction = false;
    bool coverage = false;
    bool peers = false;
    int owner = -1;
    QList<ChangeRef> links;
    bool reopen = false;
    QList<SequenceRule> orders;
    int reassignedAfter = 0;
    bool operator==(const TeamChecks&) const = default;
};

struct TeamDecision {
    QString tree;
    QStringList evidence;
    HandoffDecision choice = HandoffDecision::Pending;
    QDateTime time;
    QMap<int, QStringList> details;
};

struct HandoffTeam {
    static constexpr int kLimit = HandoffHistory::kCapacity;
    HandoffDraft source;
    QList<HandoffPart> parts;
    QHash<int, QList<PeerDecision>> decisions;
    QHash<int, TeamChecks> checks;
    QSet<int> selected;
    TeamDecision last;
    TeamDecision accepted;
    QList<Clarification> questions;
    QMap<int, QStringList> forecasts;
    QMap<int, QStringList> findings;
    QList<ScopeAgreement> agreements;

    quint64 revision() const { return revision_; }
    void changed() { ++revision_; }
    QList<int> receiptNumbers() const;
    QList<int> localTestNumbers() const;
    bool begin(const HandoffDraft& seed);
    void finish();
    bool add(const QString& name, PartRole role);
    bool addReviewers(int row);
    bool assign(int part, int row, bool include);
    int addScope(int part, const QString& rule);
    void manual(int part, int row);
    bool missingLink(int part, int row) const;
    QList<int> owners(int row) const;
    bool waitFor(int part, int prior, bool wait);
    QSet<int> prerequisites(int part) const;
    bool dependsOn(int part, int target) const;
    bool agree(const AssignmentConflict& issue, ScopeChoice choice);
    QStringList scopeRules(int part) const;
    QStringList scopeNotes(int part) const;
    bool scopePending(int part) const;
    bool deliverScope(int part, int assignment, int receipt);
    void invalidate(int part);
    QStringList blockers(int part, const HandoffHistory& history, const QString& tree) const;
    HandoffDraft draft(int part) const;
    void posted(int part, int receipt);
    bool canAssign(int part, const QString& terminal, const QString& agent, const HandoffHistory& history) const;
    Reassignment transfer(int part, const QString& name, PartRole role, bool whole, const QSet<int>& criteria) const;
    int reassign(const Reassignment& change, const QSet<int>& unfinished);
    QMap<int, QStringList> restartEvidence(int from, int to, HandoffHistory& history, int lastSession);
    void vote(int part, int row, Opinion opinion, const QString& tree, const QString& note, const QString& evidence = {});
    ReviewState consensus(int row, const QString& tree, const HandoffHistory& history) const;
    bool resolve(int row, Resolution choice, const QString& tree, const QString& reason, const HandoffHistory& history);
    bool resolved(int row, const QString& tree, const HandoffHistory& history) const;

private:
    QSet<int> transferRows(const Reassignment& change, const QSet<int>& unfinished) const;
    void moveRows(int from, int to, const QSet<int>& rows);
    void inheritAgreements(int from, int to);
    void resetAssignment(int part);
    void applyScope(int part, HandoffDraft& result) const;
    int link(int row) const;
    QHash<int, int> revisions_;
    quint64 revision_ = 0;
    quint64 nextIdentity_ = 1;
};

}  // namespace je
