#pragma once

#include "core/ColorScheme.h"

#include <atomic>

namespace je {

class PluginRegistry;

inline constexpr quint32 kDefaultFeatherAccent = 0x58e1c1;

struct UiPalette {
    QString id;
    QString name;
    bool dark;
    quint32 window;
    quint32 panel;
    quint32 foreground;
    quint32 muted;
    quint32 accent;
    quint32 selection;
    QString scheme;
    friend bool operator==(const UiPalette&, const UiPalette&) = default;
};

struct AppearanceCatalog {
    QList<UiPalette> themes;
    QList<ColorScheme> schemes;
    const UiPalette& theme(const QString& id) const;
    void addScheme(const ColorScheme& scheme);
    friend bool operator==(const AppearanceCatalog&, const AppearanceCatalog&) = default;
};

AppearanceCatalog builtinAppearance();
AppearanceCatalog loadAppearance(const PluginRegistry& registry, const QString& userFolder);
std::optional<ColorScheme> importSchemeFile(const QString& source, const QString& folder,
                                             const std::atomic_bool& cancel, QString* error);

}  // namespace je
