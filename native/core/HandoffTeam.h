#pragma once

#include "core/AgentHandoff.h"
#include "core/HandoffImpact.h"

#include <QHash>
#include <QSet>

namespace je {

enum class PartRole { Fix, Test, Review, Self };
enum class Opinion { Waiting, Agree, Revise, Unsure };
enum class ReviewState { Waiting, DifferentVersions, Disagree, Same, Missing };
enum class Resolution { Adopt, Return, Defer };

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

    QString target(const QString& id) const { return replacements.value(id, id); }
};

struct TeamChecks {
    bool integration = false;
    bool reproduction = false;
    bool coverage = false;
    bool peers = false;
    int owner = -1;
    QList<ChangeRef> links;
    bool reopen = false;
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

    bool begin(const HandoffDraft& seed);
    bool add(const QString& name, PartRole role);
    bool addReviewers(int row);
    bool assign(int part, int row, bool include);
    void manual(int part, int row);
    bool missingLink(int part, int row) const;
    QList<int> owners(int row) const;
    bool waitFor(int part, int prior, bool wait);
    QStringList blockers(int part, const HandoffHistory& history, const QString& tree) const;
    HandoffDraft draft(int part) const;
    void posted(int part, int receipt);
    void vote(int part, int row, Opinion opinion, const QString& tree, const QString& note, const QString& evidence = {});
    ReviewState consensus(int row, const QString& tree, const HandoffHistory& history) const;
    bool resolve(int row, Resolution choice, const QString& tree, const QString& reason, const HandoffHistory& history);
    bool resolved(int row, const QString& tree, const HandoffHistory& history) const;

private:
    int link(int row) const;
    bool dependsOn(int part, int target) const;
    QHash<int, int> revisions_;
};

}  // namespace je
