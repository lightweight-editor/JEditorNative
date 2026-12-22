#include "core/EnvironmentOverrides.h"

#include <QList>
#include <QtGlobal>

#include <algorithm>
#include <utility>

namespace je {

namespace {

std::optional<QByteArray> currentValue(const QByteArray& name) {
    if (!qEnvironmentVariableIsSet(name.constData())) {
        return std::nullopt;
    }
    return qgetenv(name.constData());
}

}  // namespace

void EnvironmentOverrides::remember(const QByteArray& name, std::optional<QByteArray> original) {
    const bool known = std::any_of(originals_.begin(), originals_.end(),
                                   [&name](const Original& entry) { return entry.name == name; });
    if (!known) {
        originals_.push_back({name, std::move(original)});
    }
}

void EnvironmentOverrides::set(const char* name, const QByteArray& value) {
    remember(QByteArray(name), currentValue(QByteArray(name)));
    qputenv(name, value);
}

void EnvironmentOverrides::adoptLauncherOverrides() {
    const QList<QByteArray> names = qgetenv(kLauncherOverrides).split(';');
    qunsetenv(kLauncherOverrides);
    for (const QByteArray& name : names) {
        if (name.isEmpty()) {
            continue;
        }
        const QByteArray recorded = QByteArray(kLauncherOriginalPrefix) + name;
        remember(name, currentValue(recorded));
        qunsetenv(recorded.constData());
    }
}

void EnvironmentOverrides::restore() {
    for (const Original& entry : originals_) {
        if (entry.value.has_value()) {
            qputenv(entry.name.constData(), *entry.value);
        } else {
            qunsetenv(entry.name.constData());
        }
    }
    originals_.clear();
}

}  // namespace je
