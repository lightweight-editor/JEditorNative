#pragma once

#include <QList>
#include <QMap>
#include <QStringList>

namespace je {

struct HandoffTeam;
class HandoffHistory;

enum class CollaborationKind { Match, Scope, Reply, Recheck, Ready };
enum class CollaborationAction { Plan, Scopes, Question, Opinions, Receipt, Tests, Integration };

struct CollaborationIssue {
    CollaborationKind kind;
    QString key;
    QString title;
    QMap<int, QString> affected = {};
    int order = 0;
    CollaborationAction action = CollaborationAction::Plan;
    int item = -1;
    QMap<int, QString> targets = {};
    bool operator==(const CollaborationIssue&) const = default;
};

struct AssignmentScope {
    QStringList rules;
    bool reviewOnly = false;
};

enum class ScopeOverlap { Unspecified, BothEdit, Protected, BothProtected, ReviewOnly };
enum class ScopeChoice { LeftEdits, RightEdits, LeftFirst, RightFirst };

struct AssignmentConflict {
    int left, right;
    QString path;
    ScopeOverlap kind;
    QStringList leftRules, rightRules;
    bool leftWrites = false;
    bool rightWrites = false;

    bool involves(int part) const { return left == part || right == part; }
    bool allows(ScopeChoice choice) const;
    bool operator==(const AssignmentConflict&) const = default;
};

struct ScopeAgreement {
    AssignmentConflict issue;
    ScopeChoice choice;

    int first() const;
    int second() const;
    bool ordered() const { return choice == ScopeChoice::LeftFirst || choice == ScopeChoice::RightFirst; }
    QString text(const HandoffTeam& team) const;
};

QList<AssignmentConflict> reviewAssignments(const QList<AssignmentScope>& scopes);
QList<AssignmentConflict> reviewAssignments(const HandoffTeam& team);
QList<CollaborationIssue> pendingAssignments(const HandoffTeam& team, const HandoffHistory& history, const QString& tree);

}  // namespace je
