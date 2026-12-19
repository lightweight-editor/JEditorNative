#pragma once

#include "core/GitParse.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace je {

/// 主工具列左側小工具（專案、VCS）的純邏輯，和 PyCharm New UI 的主工具列一樣。
/// The pure logic of the main toolbar's left-hand widgets (project and VCS), as in PyCharm's New UI.

/// 專案徽章上的縮寫：兩個以上的字取前兩個字的首字母（my-project → MP，JEditorNative → JN），
/// 只有一個字時取前兩個字母（jeditor → JE），中日韓文字只取一個；沒有字母或數字時為空。
/// The initials on the project badge: with two or more words the first letters of the first two
/// (my-project → MP, JEditorNative → JN), with one word its first two letters (jeditor → JE), one
/// character for CJK scripts; empty when the name has no letter or digit.
QString projectInitials(const QString& name);

/// 每次執行都相同的名稱雜湊（FNV-1a）；qHash 會隨機加鹽，顏色就會每次不同。
/// A name hash that is the same on every run (FNV-1a); qHash is randomly seeded, so colours would change.
quint32 stableNameHash(const QString& name);

/// 徽章的顏色，0xRRGGBB / The badge colours as 0xRRGGBB.
struct BadgeColours {
    quint32 background = 0;
    quint32 foreground = 0;
};

/// 由名稱決定的徽章顏色；深色主題用暗一點的底色，字色取對比較高的白或黑。
/// The badge colours chosen by the name; dark themes get a dimmer background, and the text is white or
/// near-black, whichever contrasts more.
BadgeColours projectBadgeColours(const QString& name, bool darkTheme);

/// WCAG 對比度（1 到 21）/ The WCAG contrast ratio (1 to 21).
double contrastRatio(quint32 first, quint32 second);

/// 分支彈出選單的兩組清單 / The two lists of the branch popup.
struct BranchGroups {
    QList<GitBranch> local;
    QList<GitBranch> remote;
};

/// 依本地與遠端分組。沒有篩選字時目前分支排第一、其餘保持輸入順序（最近的在前）；
/// 有篩選字時只留模糊比對得上的，分數高的在前。
/// Group into local and remote. Without a filter the current branch comes first and the rest keep the
/// input order (most recent first); with a filter only fuzzy matches remain, best first.
BranchGroups groupBranches(const QList<GitBranch>& branches, const QString& filter);

/// 篩選字是否比對得上（空字串都比對得上）/ Whether the filter matches; an empty filter matches everything.
bool matchesFilter(const QString& filter, const QString& text);

/// 進來與出去的提交數，例如「↓2 ↑1」；都是 0 時為空。
/// The incoming and outgoing commit counts, such as "↓2 ↑1"; empty when both are 0.
QString aheadBehindText(int ahead, int behind);

/// VCS 小工具上的分支名稱；分離 HEAD 時是短的提交編號。
/// The branch name on the VCS widget; the short commit id on a detached HEAD.
QString vcsBranchLabel(const QString& branch, const QString& headOid);

/// 選單上的最近專案：去掉重複與空白，最多 limit 個 / The recent projects for the menu: no duplicates or
/// blanks, at most limit.
QStringList recentProjectsForMenu(const QStringList& recent, qsizetype limit);

}  // namespace je
