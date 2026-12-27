#pragma once

#include "core/HandoffImpact.h"
#include "core/WorktreeComparison.h"

namespace je {

inline constexpr int kAdoptionFiles = 20;
inline constexpr int kAdoptionChanges = 100;
inline constexpr int kAdoptionBytes = 256 * 1024;

struct AdoptionPart {
    ChangeRef ref;
    bool right;
    OverlapSegment segment;
};

struct AdoptionInputs {
    QString ancestor, saved;
    QList<AdoptionPart> parts;
};

struct AdoptionFile {
    AdoptionInputs inputs;
    QString left, right;
    QString path, encoding, separator;
    std::array<QByteArray, 3> digests;
    QString error;
};

struct AdoptionEdit {
    int start;
    QString before, after;

    bool operator==(const AdoptionEdit&) const = default;
};

enum class AdoptionIssue { Ready, Already, Missing, Ambiguous, LocalOverlap, Adjacent, SameInsertion, Overlap };

struct AdoptionResolution {
    QList<int> parts;
    int selectionSize;
    int start;
    QString before, left, right;
    std::optional<QString> replacement;
};

struct AdoptionRegion {
    QList<int> parts;
    int selectionSize = 0;
    AdoptionIssue issue = AdoptionIssue::Ready;
    AdoptionEdit edit{};
    QString left, right;
    bool manual = false;
    bool skipped = false;
    bool localRegion = false;

    bool conflict() const;
    AdoptionResolution resolve(std::optional<QString> text) const;
};

struct AdoptionPlan {
    QList<AdoptionRegion> regions;
    QList<AdoptionEdit> edits;
    QList<DiffHunk> local;
    QString preview;
    QString error;
};

struct AdoptionReview {
    QList<int> missing, manual, unknown;
    QList<DiffHunk> differences;
    bool exact = false;
};

// 選段依版本與內容比對。目的端存檔後，只能藉新報告重新配對。
// Rebind after a destination save only via a new report, matching source versions and content.
int recheckAdoption(const IntegrationReport& report, const ChangeRef& ref);
bool validAdoptionSelection(const QList<ChangeRef>& refs);
bool validAdoptionEdits(const QString& buffer, const QList<AdoptionEdit>& edits);
AdoptionPlan planAdoption(const AdoptionInputs& inputs, const QString& buffer,
                          const QList<AdoptionResolution>& resolutions = {});
AdoptionReview reviewAdoption(const AdoptionInputs& inputs, const AdoptionPlan& plan, const QString& saved,
                              const IntegrationReport& report);

// 僅在背景工作執行。使用檢查點判斷版本，另讀三個實體檔案以辨認換行、連結與外部修改。
// Workers only. Checkpoints identify versions. Check all three disk files for line endings, links and external edits.
QList<AdoptionFile> readAdoptionFiles(const WorktreeComparison& comparison, const IntegrationCheck& check,
                                      const QList<IntegrationSelection>& selected, const QList<QList<ChangeRef>>& groups,
                                      const std::shared_ptr<std::atomic_bool>& cancelled);
AdoptionFile readAdoptionFile(const WorktreeComparison& comparison, const IntegrationCheck& check,
                              const QList<IntegrationSelection>& selected, const QList<ChangeRef>& refs,
                              const std::shared_ptr<std::atomic_bool>& cancelled);

}  // namespace je
