#include "core/MainToolbarModel.h"

#include "core/FuzzyMatch.h"
#include "core/LspTypes.h"

#include <QSet>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace je {

namespace {

constexpr qsizetype kInitialsLength = 2;
constexpr qsizetype kShortOidLength = 8;
// 中日韓部首起的字元都是全形：徽章只放得下一個 / From the CJK radicals on, characters are full width; the badge
// holds only one.
constexpr char16_t kFirstWideCodePoint = 0x2E80;

constexpr char16_t kIncomingArrow = 0x2193;
constexpr char16_t kOutgoingArrow = 0x2191;

constexpr quint32 kFnvOffset = 2166136261U;
constexpr quint32 kFnvPrime = 16777619U;

// 徽章的底色，色相分散，彼此容易分辨 / The badge backgrounds, spread over the hues so they are easy to tell apart.
constexpr std::array<quint32, 10> kBadgePalette{0x4F7DD9, 0x8E5FD3, 0xD0548A, 0xE0733A, 0x3E9E6E,
                                                0x2F9AA8, 0xC9A227, 0x6C7A89, 0xB4533F, 0x5A8F29};
// 深色主題把底色調暗，不在暗背景上刺眼 / Dark themes dim the background so it does not glare on a dark window.
constexpr double kDarkDimming = 0.78;
constexpr quint32 kLightText = 0xFFFFFF;
constexpr quint32 kDarkText = 0x1E1F22;

constexpr int kRedShift = 16;
constexpr int kGreenShift = 8;
constexpr quint32 kChannelMask = 0xFF;
constexpr double kChannelMax = 255.0;
// sRGB 轉線性亮度與 WCAG 相對亮度的常數 / The constants of the sRGB-to-linear transfer and WCAG relative luminance.
constexpr double kLinearThreshold = 0.04045;
constexpr double kLinearSlope = 12.92;
constexpr double kGammaOffset = 0.055;
constexpr double kGammaScale = 1.055;
constexpr double kGamma = 2.4;
constexpr double kRedWeight = 0.2126;
constexpr double kGreenWeight = 0.7152;
constexpr double kBlueWeight = 0.0722;
constexpr double kContrastOffset = 0.05;

quint32 channel(quint32 rgb, int shift) {
    return (rgb >> shift) & kChannelMask;
}

double linearChannel(quint32 value) {
    const double c = value / kChannelMax;
    return c <= kLinearThreshold ? c / kLinearSlope : std::pow((c + kGammaOffset) / kGammaScale, kGamma);
}

double relativeLuminance(quint32 rgb) {
    return kRedWeight * linearChannel(channel(rgb, kRedShift)) + kGreenWeight * linearChannel(channel(rgb, kGreenShift)) +
           kBlueWeight * linearChannel(channel(rgb, 0));
}

quint32 dimmed(quint32 rgb) {
    const auto scale = [rgb](int shift) {
        return static_cast<quint32>(std::lround(channel(rgb, shift) * kDarkDimming)) << shift;
    };
    return scale(kRedShift) | scale(kGreenShift) | scale(0);
}

// 以非字母數字和小寫接大寫的地方分字：JEditorNative → JEditor、Native；my_project → my、project
// Split at non-alphanumerics and where a lower-case letter meets an upper-case one: JEditorNative → JEditor,
// Native; my_project → my, project.
QStringList nameWords(const QString& name) {
    QStringList words;
    QString word;
    for (const QChar ch : name) {
        const bool boundary = ch.isUpper() && !word.isEmpty() && word.back().isLower();
        if (!ch.isLetterOrNumber() || boundary) {
            if (!word.isEmpty()) {
                words.append(std::exchange(word, QString()));
            }
        }
        if (ch.isLetterOrNumber()) {
            word.append(ch);
        }
    }
    if (!word.isEmpty()) {
        words.append(word);
    }
    return words;
}

bool isWide(QChar ch) {
    return ch.unicode() >= kFirstWideCodePoint;
}

// 有篩選字時依分數排，分數相同保留原本順序 / With a filter, rank by score and keep the original order on ties.
QList<GitBranch> filtered(const QList<GitBranch>& branches, const QString& filter) {
    QList<std::pair<int, GitBranch>> scored;
    for (const GitBranch& branch : branches) {
        const int score = fuzzyScore(filter, branch.name);
        if (score >= 0) {
            scored.append({score, branch});
        }
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    QList<GitBranch> result;
    result.reserve(scored.size());
    for (const auto& entry : scored) {
        result.append(entry.second);
    }
    return result;
}

// 目前分支移到最前面，其餘順序不變 / Move the current branch to the front and leave the rest in order.
void currentFirst(QList<GitBranch>& branches) {
    for (qsizetype i = 0; i < branches.size(); ++i) {
        if (branches.at(i).current) {
            branches.move(i, 0);
            return;
        }
    }
}

}  // namespace

QString projectInitials(const QString& name) {
    const QStringList words = nameWords(name);
    if (words.isEmpty()) {
        return {};
    }
    QString initials;
    if (words.size() >= kInitialsLength) {
        initials = QString(words.at(0).front()) + words.at(1).front();
    } else {
        initials = words.front().left(kInitialsLength);
    }
    if (isWide(initials.front())) {
        initials.truncate(1);
    } else if (initials.size() > 1 && isWide(initials.at(1))) {
        initials.truncate(1);
    }
    return initials.toUpper();
}

quint32 stableNameHash(const QString& name) {
    quint32 hash = kFnvOffset;
    for (const QChar ch : name) {
        hash ^= ch.unicode();
        hash *= kFnvPrime;
    }
    return hash;
}

BadgeColours projectBadgeColours(const QString& name, bool darkTheme) {
    const quint32 base = kBadgePalette.at(stableNameHash(name) % kBadgePalette.size());
    BadgeColours colours;
    colours.background = darkTheme ? dimmed(base) : base;
    colours.foreground = contrastRatio(colours.background, kLightText) >= contrastRatio(colours.background, kDarkText)
                             ? kLightText
                             : kDarkText;
    return colours;
}

double contrastRatio(quint32 first, quint32 second) {
    const double a = relativeLuminance(first);
    const double b = relativeLuminance(second);
    return (std::max(a, b) + kContrastOffset) / (std::min(a, b) + kContrastOffset);
}

bool matchesFilter(const QString& filter, const QString& text) {
    return filter.trimmed().isEmpty() || fuzzyScore(filter.trimmed(), text) >= 0;
}

BranchGroups groupBranches(const QList<GitBranch>& branches, const QString& filter) {
    BranchGroups groups;
    for (const GitBranch& branch : branches) {
        (branch.remote ? groups.remote : groups.local).append(branch);
    }
    const QString pattern = filter.trimmed();
    if (pattern.isEmpty()) {
        currentFirst(groups.local);
        return groups;
    }
    groups.local = filtered(groups.local, pattern);
    groups.remote = filtered(groups.remote, pattern);
    return groups;
}

QString aheadBehindText(int ahead, int behind) {
    QStringList parts;
    if (behind > 0) {
        parts.append(QChar(kIncomingArrow) + QString::number(behind));
    }
    if (ahead > 0) {
        parts.append(QChar(kOutgoingArrow) + QString::number(ahead));
    }
    return parts.join(u' ');
}

QString vcsBranchLabel(const QString& branch, const QString& headOid) {
    return branch.isEmpty() ? headOid.left(kShortOidLength) : branch;
}

QStringList recentProjectsForMenu(const QStringList& recent, qsizetype limit) {
    QStringList result;
    QSet<QString> seen;
    for (const QString& root : recent) {
        if (result.size() >= limit) {
            break;
        }
        const QString key = pathKey(root.trimmed());
        if (!key.isEmpty() && !seen.contains(key)) {
            seen.insert(key);
            result.append(root.trimmed());
        }
    }
    return result;
}

}  // namespace je
