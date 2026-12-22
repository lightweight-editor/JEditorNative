#include "core/UiTones.h"

#include <algorithm>
#include <cmath>

namespace je {

namespace {

constexpr quint32 kWhite = 0xffffff;
constexpr quint32 kInk = 0x0b1017;
constexpr int kChannelBits = 8;
constexpr quint32 kChannelMask = 0xff;
// 色調離底色多遠：文字色佔的比例 / How far each tone sits from its base, as a share of the text colour.
constexpr double kBorderShare = 0.13;
constexpr double kOutlineShare = 0.30;
constexpr double kHoverShare = 0.07;
constexpr double kPressedShare = 0.13;
constexpr double kRaisedShare = 0.035;
constexpr double kControlShare = 0.07;
constexpr double kControlHoverShare = 0.13;
constexpr double kLightRaisedShare = 0.6;
// 黑底白字這種高對比主題，線條也要明顯 / In a black-and-white theme the lines must stand out as well.
constexpr double kHighContrast = 18.0;
constexpr double kHighContrastBoost = 2.6;
// 一般文字與圖形的最低對比（WCAG AA）/ The minimum contrast of text and of graphics (WCAG AA).
constexpr double kTextContrast = 4.5;
constexpr double kGraphicContrast = 3.0;
// 白字在強調色上達到這個對比就用白字，視覺上比深色字自然
// White text on the accent is used from this contrast on; it looks more natural than dark text.
constexpr double kWhiteOnAccent = 4.0;
constexpr double kReadableStep = 0.08;

double channel(quint32 color, int index) {
    return static_cast<double>((color >> (index * kChannelBits)) & kChannelMask);
}

// WCAG 相對亮度，常數來自規格 / The WCAG relative luminance; the constants come from the specification.
double luminance(quint32 color) {
    const auto linear = [](double value) {
        const double share = value / 255.0;
        return share <= 0.04045 ? share / 12.92 : std::pow((share + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(channel(color, 2)) + 0.7152 * linear(channel(color, 1)) + 0.0722 * linear(channel(color, 0));
}

struct StatusColors {
    quint32 success;
    quint32 warning;
    quint32 error;
    quint32 info;
};

constexpr StatusColors kDarkStatus{0x5fb865, 0xf2c55c, 0xf97583, 0x6cb2ff};
constexpr StatusColors kLightStatus{0x1f8a3b, 0x9a6700, 0xcf222e, 0x0969da};

}  // namespace

double contrastRatio(quint32 first, quint32 second) {
    constexpr double kFlare = 0.05;
    const double a = luminance(first) + kFlare;
    const double b = luminance(second) + kFlare;
    return std::max(a, b) / std::min(a, b);
}

quint32 mixColors(quint32 from, quint32 to, double amount) {
    const double share = std::clamp(amount, 0.0, 1.0);
    quint32 result = 0;
    for (int index = 0; index < 3; ++index) {
        const double value = channel(from, index) + (channel(to, index) - channel(from, index)) * share;
        result |= static_cast<quint32>(std::lround(value)) << (index * kChannelBits);
    }
    return result;
}

quint32 readableOn(quint32 color, quint32 background, double ratio) {
    const quint32 target = contrastRatio(kWhite, background) >= contrastRatio(0, background) ? kWhite : 0;
    quint32 result = color;
    for (double share = kReadableStep; contrastRatio(result, background) < ratio && share <= 1.0; share += kReadableStep) {
        result = mixColors(color, target, share);
    }
    return result;
}

UiTones uiTones(const UiPalette& palette) {
    const double boost = contrastRatio(palette.window, palette.foreground) >= kHighContrast && palette.dark ? kHighContrastBoost : 1.0;
    const auto tint = [&palette, boost](quint32 base, double share) { return mixColors(base, palette.foreground, share * boost); };
    const StatusColors& status = palette.dark ? kDarkStatus : kLightStatus;
    // 狀態色可能出現在外框或面板上，兩者都要看得清楚 / Status colours appear on the frame and on panels alike.
    const auto legible = [&palette](quint32 color, double ratio) {
        return readableOn(readableOn(color, palette.panel, ratio), palette.window, ratio);
    };
    UiTones tones{};
    tones.border = tint(palette.window, kBorderShare);
    tones.outline = readableOn(tint(palette.window, kOutlineShare), palette.panel, kGraphicContrast);
    tones.hover = tint(palette.panel, kHoverShare);
    tones.pressed = tint(palette.panel, kPressedShare);
    tones.raised = palette.dark ? tint(palette.window, kRaisedShare) : mixColors(palette.panel, kWhite, kLightRaisedShare);
    tones.control = palette.dark ? tint(palette.window, kControlShare) : tones.raised;
    tones.controlHover = tint(palette.window, palette.dark ? kControlHoverShare : kHoverShare);
    tones.accentText = contrastRatio(kWhite, palette.accent) >= kWhiteOnAccent ? kWhite : kInk;
    tones.selectionText = readableOn(palette.foreground, palette.selection, kTextContrast);
    tones.link = legible(palette.accent, kTextContrast);
    tones.success = legible(status.success, kGraphicContrast);
    tones.warning = legible(status.warning, kGraphicContrast);
    tones.error = legible(status.error, kTextContrast);
    tones.info = legible(status.info, kGraphicContrast);
    return tones;
}

}  // namespace je
