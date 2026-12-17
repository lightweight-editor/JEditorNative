#include "core/InspectionRules.h"

#include "core/LspTypes.h"
#include "core/Settings.h"

#include <QFileInfo>
#include <QObject>

namespace je {

bool InspectionRule::supports(InspectionTarget file) const {
    return file == target || (file == InspectionTarget::Python && target == InspectionTarget::Documentation);
}

const QList<InspectionRule>& inspectionRules() {
    using Target = InspectionTarget;
    static const QList<InspectionRule> rules = {
        {QStringLiteral("JE001"), QObject::tr("Package requirement is missing"), Target::Dependencies, true},
        {QStringLiteral("JE002"), QObject::tr("Installed package version does not satisfy the requirement"), Target::Dependencies, true},
        {QStringLiteral("JE003"), QObject::tr("Use Series.to_list()"), Target::Python, false},
        {QStringLiteral("JE004"), QObject::tr("Ambiguous pandas truth value"), Target::Python, true},
        {QStringLiteral("JE005"), QObject::tr("Division by zero"), Target::Python, true},
        {QStringLiteral("JE006"), QObject::tr("Argument repeats the default value"), Target::Python, false},
        {QStringLiteral("JE007"), QObject::tr("String conversion without __str__ or __repr__"), Target::Python, false},
        {QStringLiteral("JE008"), QObject::tr("Invalid lazy import placement"), Target::Python, true},
        {QStringLiteral("JE009"), QObject::tr("Redundant lazy import"), Target::Python, true},
        {QStringLiteral("JE010"), QObject::tr("Namespace lookup of a lazy import"), Target::Python, false},
        {QStringLiteral("JE011"), QObject::tr("Docstring type differs from the annotation or inferred type"), Target::Python, true},
        {QStringLiteral("JE012"), QObject::tr("Notebook global reassigned in another cell"), Target::Notebook, true},
        {QStringLiteral("JE013"), QObject::tr("Python 2 classic class"), Target::Python, false},
        {QStringLiteral("JE014"), QObject::tr("Python 2 old-style subclass"), Target::Python, false},
        {QStringLiteral("JE015"), QObject::tr("Python 2 class without __init__"), Target::Python, false},
        {QStringLiteral("JE016"), QObject::tr("Conflicting method decorators"), Target::Python, true},
        {QStringLiteral("JE017"), QObject::tr("Redundant continuation backslash"), Target::Python, true},
        {QStringLiteral("JE018"), QObject::tr("Method decorator outside a class"), Target::Python, false},
        {QStringLiteral("JE019"), QObject::tr("Python 2 source without an encoding declaration"), Target::Python, false},
        {QStringLiteral("JE020"), QObject::tr("Value used from a function that returns nothing"), Target::Python, true},
        {QStringLiteral("JE021"), QObject::tr("Cast between unrelated types"), Target::Python, true},
        {QStringLiteral("JE022"), QObject::tr("Unnecessary type cast"), Target::Python, false},
        {QStringLiteral("JE023"), QObject::tr("Name shadows an outer binding"), Target::Python, false},
        {QStringLiteral("JE024"), QObject::tr("Unknown reStructuredText role"), Target::Documentation, false},
    };
    return rules;
}

InspectionTarget inspectionTarget(const QString& path) {
    const QFileInfo file(path);
    const QString ext = file.suffix().toLower();
    if (ext == "py" || ext == "pyw" || ext == "pyi") {
        return InspectionTarget::Python;
    }
    if (ext == "ipynb") {
        return InspectionTarget::Notebook;
    }
    if (ext == "rst" || ext == "rest") {
        return InspectionTarget::Documentation;
    }
    if (file.fileName().compare("pyproject.toml", Qt::CaseInsensitive) == 0
        || (ext == "txt" && (file.fileName().startsWith("requirements", Qt::CaseInsensitive)
                            || file.path().section(u'/', -1).compare("requirements", Qt::CaseInsensitive) == 0))) {
        return InspectionTarget::Dependencies;
    }
    return InspectionTarget::Unsupported;
}

QStringList defaultInspections(InspectionTarget target) {
    QStringList codes;
    for (const auto& rule : inspectionRules()) {
        if (rule.supports(target) && rule.enabledByDefault) {
            codes.append(rule.code);
        }
    }
    return codes;
}

InspectionProfiles inspectionProfiles(const QString& root) {
    const auto values = openSettings()->value(projectKey(root, settings_keys::kFileInspections)).toMap();
    InspectionProfiles profiles;
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        profiles.insert(it.key(), it.value().toStringList());
    }
    return profiles;
}

QStringList fileInspections(const QString& root, const QString& path) {
    return inspectionProfiles(root).value(pathKey(path), defaultInspections(inspectionTarget(path)));
}

void saveFileInspections(const QString& root, const QString& path, const QStringList& codes) {
    auto settings = openSettings();
    const QString key = projectKey(root, settings_keys::kFileInspections);
    auto values = settings->value(key).toMap();
    if (codes == defaultInspections(inspectionTarget(path))) {
        values.remove(pathKey(path));
    } else {
        values.insert(pathKey(path), codes);
    }
    settings->setValue(key, values);
}

}  // namespace je
