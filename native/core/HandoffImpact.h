#pragma once

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QStringList>

namespace je {

struct HandoffTeam;
struct IntegrationItem;
struct IntegrationReport;

struct ChangeRef {
    QStringList pinnedVersions;
    QString destinationTree;
    QString source;
    QString path;
    int baseStart, baseCount, targetStart, targetCount;
    QByteArray sourceBlob, sourceMode, destinationBlob, destinationMode, oldPathBlob, oldPathMode;
    bool operator==(const ChangeRef&) const = default;
};

ChangeRef changeRef(const IntegrationReport& report, const IntegrationItem& item);
int matchingChange(const IntegrationReport& report, const ChangeRef& ref);
// 只用於定位預覽。驗收必須用 matchingChange 核對完整版本。
// Preview only. Acceptance requires an exact version match through matchingChange.
int matchingSourceRange(const IntegrationReport& report, const ChangeRef& ref);
int replacementRange(const IntegrationReport& report, const ChangeRef& previous);
QList<ChangeRef> outdatedLinks(const IntegrationReport& report, const QList<ChangeRef>& links);
bool satisfiesChanges(const IntegrationReport& report, const QList<ChangeRef>& links);

struct Clarification {
    struct Delivery {
        int revision = 0;
        int assignment = 0;
        int receipt = 0;
    };
    QString source;
    QString question;
    QString answer;
    QSet<int> rows;
    QHash<int, Delivery> delivery;
    int revision = 0;

    void revise(const QString& text, const QString& response, const QSet<int>& affected);
    void delivered(int part, int assignment, int receipt);
    bool waiting(int part, int assignment) const;
};

using ImpactPaths = QMap<int, QList<QList<int>>>;
ImpactPaths impactOf(const HandoffTeam& team, int row);

}  // namespace je
