#include "core/AppearanceCatalog.h"

#include "core/PluginFiles.h"
#include "core/PluginRegistry.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

namespace je {

namespace {

constexpr int kMaxAssets = 512;
constexpr qint64 kMaxCatalogBytes = 16 * 1024 * 1024;
constexpr int kRgbDigits = 6;

// 介面主題：視窗（外框）、面板（清單與樹的底色）、文字、次要文字、強調色、選取，以及預設的編輯器配色。
// 兩組 Islands 與 Dark、Light、Darcula、High Contrast 的值取自 PyCharm 內建的主題。
// UI themes: window (the frame), panel (lists and trees), text, muted text, accent, selection and
// the default editor scheme. Islands, Dark, Light, Darcula and High Contrast carry PyCharm's values.
const QList<UiPalette> kUiThemes = {
    {"feather", "Feather", true, 0x17212f, 0x111a27, 0xe6edf5, 0x98abc1, kDefaultFeatherAccent, 0x214d55, "github-dark"},
    {"feather-light", "Feather Light", false, 0xe4ebf1, 0xf8fafc, 0x17212f, 0x566679, 0x0f8f78, 0xc9ebe2, "github-light"},
    {"islands-dark", "Islands Dark", true, 0x26282c, 0x191a1c, 0xd1d3d9, 0x868a91, 0x3871e1, 0x2a4371, "islands-dark"},
    {"dark", "Dark", true, 0x2b2d30, 0x2b2d30, 0xdfe1e5, 0x868a91, 0x3574f0, 0x2e436e, "dark"},
    {"darcula", "Darcula", true, 0x3c3f41, 0x3c3f41, 0xbbbbbb, 0x808080, 0x4b6eaf, 0x4b6eaf, "darcula"},
    {"high-contrast", "High Contrast", true, 0x000000, 0x000000, 0xffffff, 0xe0861f, 0x1aebff, 0x3333ff, "high-contrast"},
    {"islands-light", "Islands Light", false, 0xe9eaee, 0xf7f8f9, 0x000000, 0x6c707e, 0x3871e1, 0xd0dffe, "light"},
    {"light", "Light", false, 0xf7f8fa, 0xffffff, 0x000000, 0x6c707e, 0x3574f0, 0xd4e2ff, "light"},
    {"paper", "Paper (warm light)", false, 0xeee8d5, 0xfdf6e3, 0x3b3a32, 0x8a8a7a, 0x268bd2, 0xe2d9bc, "solarized-light"},
};

bool applyPaletteColors(UiPalette& palette, const QJsonObject& colors) {
    struct Field {
        const char* key;
        quint32 UiPalette::*value;
    };
    static const Field fields[] = {
        {"windowBackground", &UiPalette::window}, {"panelBackground", &UiPalette::panel},
        {"foreground", &UiPalette::foreground}, {"mutedForeground", &UiPalette::muted},
        {"accent", &UiPalette::accent}, {"uiSelection", &UiPalette::selection},
    };
    for (const auto& field : fields) {
        const auto value = colors.value(QLatin1StringView(field.key));
        if (value.isUndefined()) {
            continue;
        }
        auto text = value.toString().trimmed();
        if (text.startsWith(u'#')) {
            text.remove(0, 1);
        }
        if (text.size() != kRgbDigits || parseHexColor(text) == kNoColor) {
            return false;
        }
        palette.*(field.value) = parseHexColor(text);
    }
    return true;
}

std::optional<UiPalette> parsePluginTheme(const QByteArray& bytes, const PluginInfo& plugin,
                                          const PluginContribution& contribution) {
    const auto object = QJsonDocument::fromJson(bytes).object();
    if (object.isEmpty() || !object.value("colors").isObject()) {
        return {};
    }
    const QString fallback = object.value("dark").toBool(true) ? QStringLiteral("feather") : QStringLiteral("light");
    const QString parent = object.value("parent").toString(fallback);
    const auto base = std::find_if(kUiThemes.cbegin(), kUiThemes.cend(), [&parent](const auto& item) {
        return item.id == parent;
    });
    if (base == kUiThemes.cend()) {
        return {};
    }
    UiPalette theme = *base;
    const auto relative = QDir(plugin.directory).relativeFilePath(contribution.file);
    theme.id = QStringLiteral("plugin:%1/%2").arg(plugin.id, relative);
    theme.name = contribution.name.isEmpty() ? object.value("name").toString(QFileInfo(relative).completeBaseName())
                                              : contribution.name;
    theme.dark = object.value("dark").toBool(base->dark);
    theme.scheme = object.value("scheme").toString(base->scheme);
    if (!applyPaletteColors(theme, object.value("colors").toObject())) {
        return {};
    }
    return theme;
}

struct ReadBudget {
    int count = kMaxAssets;
    qint64 bytes = kMaxCatalogBytes;

    QByteArray read(const QString& path) {
        if (count <= 0 || bytes <= 0) {
            return {};
        }
        --count;
        auto data = readPluginFile(path, std::min(kMaxSchemeFileBytes, bytes), nullptr);
        bytes -= data.size();
        return data;
    }
};

void addPlugin(AppearanceCatalog& catalog, const PluginInfo& plugin, ReadBudget& budget) {
    for (const auto& entry : plugin.themes) {
        if (const auto theme = parsePluginTheme(budget.read(entry.file), plugin, entry)) {
            catalog.themes.removeIf([&theme](const auto& item) { return item.id == theme->id; });
            catalog.themes.append(*theme);
        }
    }
    for (const auto& entry : plugin.colorSchemes) {
        if (const auto scheme = parseSchemeFile(entry.file, budget.read(entry.file), nullptr)) {
            catalog.addScheme(*scheme);
        }
    }
}

}  // namespace

const UiPalette& AppearanceCatalog::theme(const QString& id) const {
    for (const auto& palette : themes) {
        if (palette.id == id) {
            return palette;
        }
    }
    return kUiThemes.first();
}

void AppearanceCatalog::addScheme(const ColorScheme& scheme) {
    schemes.removeIf([&scheme](const ColorScheme& existing) { return existing.id == scheme.id; });
    schemes.append(scheme);
}

AppearanceCatalog builtinAppearance() {
    return {kUiThemes, builtinColorSchemes()};
}

AppearanceCatalog loadAppearance(const PluginRegistry& registry, const QString& userFolder) {
    auto result = builtinAppearance();
    ReadBudget budget;
    for (const auto& plugin : registry.plugins()) {
        if (plugin.enabled) {
            addPlugin(result, plugin, budget);
        }
    }
    if (!userFolder.isEmpty() && !pluginLink(QFileInfo(userFolder))) {
        QDirIterator files(userFolder, {QStringLiteral("*.json"), QStringLiteral("*.icls")}, QDir::Files);
        while (budget.count > 0 && budget.bytes > 0 && files.hasNext()) {
            const auto path = files.next();
            if (const auto scheme = parseSchemeFile(path, budget.read(path), nullptr)) {
                result.addScheme(*scheme);
            }
        }
    }
    return result;
}

std::optional<ColorScheme> importSchemeFile(const QString& source, const QString& folder,
                                             const std::atomic_bool& cancel, QString* error) {
    const auto bytes = readPluginFile(source, kMaxSchemeFileBytes, error);
    if (cancel.load() || bytes.isEmpty()) {
        return {};
    }
    const auto target = pluginChild(folder, QFileInfo(source).fileName());
    if (target.isEmpty() || !QDir().mkpath(folder)) {
        *error = QStringLiteral("invalid color scheme destination");
        return {};
    }
    // 先解析再提交，無效檔案不會覆蓋原來可用的配色。
    // Parse before committing so invalid data cannot replace a working colour scheme.
    const auto scheme = parseSchemeFile(target, bytes, error);
    if (!scheme || cancel.load()) {
        return {};
    }
    if (QFileInfo(source).absoluteFilePath() != QFileInfo(target).absoluteFilePath()) {
        QSaveFile file(target);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || cancel.load() || !file.commit()) {
            *error = file.errorString();
            return {};
        }
    }
    return scheme;
}

}  // namespace je
