#include "core/HandoffImpact.h"

#include "core/HandoffTeam.h"
#include "core/WorktreeComparison.h"

#include <algorithm>

namespace je {

ChangeRef changeRef(const IntegrationReport& report, const IntegrationItem& item) {
    QStringList versions{report.leftTree, report.rightTree, report.tree, report.destination};
    for (const auto& root : report.roots) {
        versions.append(root.path);
    }
    return {versions, item.source, item.path, item.baseStart, item.baseCount, item.targetStart, item.targetCount,
            item.sourceBlob, item.sourceMode, item.destinationBlob, item.destinationMode, item.oldPathBlob, item.oldPathMode};
}

int matchingChange(const IntegrationReport& report, const ChangeRef& ref) {
    int found = -1;
    for (int i = 0; i < report.items.size(); ++i) {
        const auto& item = report.items.at(i);
        if (item.path != ref.path || changeRef(report, item) != ref) {
            continue;
        }
        if (found >= 0) {
            return -1;
        }
        found = i;
    }
    return found;
}

bool satisfiesChanges(const IntegrationReport& report, const QList<ChangeRef>& links) {
    if (report.items.isEmpty()) {
        return false;
    }
    if (links.isEmpty()) {
        return std::all_of(report.items.cbegin(), report.items.cend(), [](const auto& item) { return item.satisfied(); });
    }
    for (const auto& ref : links) {
        const int index = matchingChange(report, ref);
        if (index < 0 || !report.items.at(index).satisfied()) {
            return false;
        }
    }
    return true;
}

void Clarification::revise(const QString& text, const QString& response, const QSet<int>& affected) {
    if (question != text || answer != response || rows != affected) {
        ++revision;
        question = text;
        answer = response;
        rows = affected;
    }
}

void Clarification::delivered(int part, int assignment, int receipt) {
    delivery.insert(part, {revision, assignment, receipt});
}

bool Clarification::waiting(int part, int assignment) const {
    const auto it = delivery.constFind(part);
    return answer.trimmed().isEmpty() || it == delivery.cend() || it->revision != revision || it->assignment != assignment;
}

ImpactPaths impactOf(const HandoffTeam& team, int row) {
    ImpactPaths paths;
    if (row < 0 || row >= team.source.items.size()) {
        return paths;
    }
    QList<QList<int>> pending;
    for (int owner : team.owners(row)) {
        pending.append(QList<int>{owner});
    }
    while (!pending.isEmpty()) {
        const auto path = pending.takeFirst();
        paths[path.last()].append(path);
        for (int i = 0; i < team.parts.size(); ++i) {
            if (!path.contains(i) && team.parts.at(i).prerequisites.contains(path.last())) {
                auto next = path;
                next.append(i);
                pending.append(next);
            }
        }
    }
    return paths;
}

}  // namespace je
