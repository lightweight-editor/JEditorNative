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
        {QStringLiteral("JE025"), QObject::tr("Global name has no module-level binding"), Target::Python, false},
    };
    return rules;
}

namespace {

// 保留工具的公開識別字，方便依診斷代碼或 Ruff 規則名稱搜尋。
// Keep the public tool identifiers searchable by diagnostic code and Ruff rule name.
struct RuffRule {
    const char* code;
    const char* name;
    bool preview = false;
};

constexpr RuffRule kRuffRules[] = {
    {"A001", "builtin-variable-shadowing"},
    {"A002", "builtin-parameter-shadowing"},
    {"A003", "builtin-attribute-shadowing"},
    {"A004", "builtin-import-shadowing"},
    {"A005", "stdlib-module-shadowing"},
    {"ANN001", "unannotated-parameter"},
    {"ANN002", "unannotated-args"},
    {"ANN003", "unannotated-kwargs"},
    {"ANN201", "missing-return-annotation-for-public-function"},
    {"ANN202", "missing-return-annotation-for-private-function"},
    {"ANN204", "missing-return-annotation-for-special-method"},
    {"ANN205", "missing-return-annotation-for-static-method"},
    {"ANN206", "missing-return-annotation-for-class-method"},
    {"ARG001", "unused-function-parameter"},
    {"ARG002", "unused-method-parameter"},
    {"ARG003", "unused-class-method-parameter"},
    {"ARG004", "unused-static-method-parameter"},
    {"ARG005", "unused-lambda-parameter"},
    {"B006", "mutable-parameter-default"},
    {"B018", "useless-expression"},
    {"B034", "re-sub-positional-arguments"},
    {"BLE001", "catch-exception-or-base-exception"},
    {"C405", "unnecessary-literal-set"},
    {"C406", "unnecessary-literal-dict"},
    {"C408", "unnecessary-collection-call"},
    {"D100", "undocumented-public-module"},
    {"D101", "undocumented-public-class"},
    {"D102", "undocumented-public-method"},
    {"D103", "undocumented-public-function"},
    {"D104", "undocumented-public-package"},
    {"D105", "undocumented-magic-method"},
    {"D106", "undocumented-public-nested-class"},
    {"D107", "undocumented-public-init"},
    {"D300", "unconventional-docstring-quotes"},
    {"D417", "undocumented-parameter"},
    {"D419", "empty-docstring"},
    {"E101", "mixed-spaces-and-tabs"},
    {"E703", "useless-semicolon"},
    {"E711", "none-comparison"},
    {"E722", "bare-except"},
    {"F401", "unused-import"},
    {"F404", "late-future-import"},
    {"F501", "percent-format-invalid-syntax"},
    {"F502", "percent-format-expected-mapping"},
    {"F503", "percent-format-expected-sequence"},
    {"F504", "percent-format-unused-named-arguments"},
    {"F505", "percent-format-missing-argument"},
    {"F506", "percent-format-mixed-positional-and-named"},
    {"F507", "percent-format-positional-count-mismatch"},
    {"F508", "percent-format-star-requires-sequence"},
    {"F509", "percent-format-unsupported-format-character"},
    {"F521", "str-format-invalid-syntax"},
    {"F522", "str-format-unused-keyword-arguments"},
    {"F523", "str-format-unused-positional-arguments"},
    {"F524", "str-format-missing-arguments"},
    {"F525", "str-format-mixed-placeholder-numbering"},
    {"F601", "multi-value-repeated-key-literal"},
    {"F811", "redefined-while-unused"},
    {"F821", "undefined-name"},
    {"F841", "unused-variable"},
    {"FURB113", "repeated-append", true},
    {"N801", "non-camel-case-class-name"},
    {"N802", "non-lowercase-function-name"},
    {"N803", "non-lowercase-parameter-name"},
    {"N804", "class-method-receiver-not-named-cls"},
    {"N805", "instance-method-receiver-not-named-self"},
    {"N806", "non-lowercase-variable-in-function"},
    {"N807", "dunder-function-name"},
    {"N811", "constant-imported-as-non-constant"},
    {"N812", "lowercase-imported-as-non-lowercase"},
    {"N813", "camel-case-imported-as-lowercase"},
    {"N814", "camel-case-imported-as-constant"},
    {"N815", "mixed-case-variable-in-class-scope"},
    {"N816", "mixed-case-variable-in-global-scope"},
    {"N817", "camel-case-imported-as-acronym"},
    {"N818", "exception-class-without-error-suffix"},
    {"PD011", "pandas-use-of-dot-values"},
    {"PGH003", "blanket-type-ignore"},
    {"PIE800", "unnecessary-spread"},
    {"PLC1802", "len-test"},
    {"PLC2401", "non-ascii-name"},
    {"PLE0101", "return-in-init"},
    {"PLE1300", "bad-string-format-character"},
    {"PLE1307", "bad-string-format-type"},
    {"PLE1310", "bad-str-strip-call"},
    {"PLR0206", "property-with-parameters"},
    {"PLR1716", "boolean-chained-comparison"},
    {"PLR6104", "non-augmented-assignment", true},
    {"PLR6301", "unused-self", true},
    {"PLW0642", "self-or-cls-assignment"},
    {"PLW2901", "redefined-for-or-with-target"},
    {"RET503", "implicit-return"},
    {"RUF006", "asyncio-dangling-task"},
    {"SIM210", "if-expr-with-true-false"},
    {"SIM211", "if-expr-with-false-true"},
    {"SLF001", "private-member-access"},
    {"TID252", "relative-imports"},
    {"UP034", "extraneous-parentheses"},
    {"W191", "tab-indentation"},
    {"W605", "invalid-escape-sequence"},
};

constexpr const char* kPyrightRules[] = {
    "reportAbstractUsage",
    "reportArgumentType",
    "reportAssignmentType",
    "reportAttributeAccessIssue",
    "reportCallIssue",
    "reportDeprecated",
    "reportGeneralTypeIssues",
    "reportIgnoreCommentWithoutRule",
    "reportIncompatibleMethodOverride",
    "reportInconsistentConstructor",
    "reportInconsistentOverload",
    "reportIndexIssue",
    "reportInvalidCast",
    "reportInvalidTypeForm",
    "reportMissingImports",
    "reportMissingModuleSource",
    "reportMissingSuperCall",
    "reportMissingTypeStubs",
    "reportPossiblyUnboundVariable",
    "reportPrivateUsage",
    "reportRedeclaration",
    "reportReturnType",
    "reportSelfClsParameterName",
    "reportTypedDictNotRequiredAccess",
    "reportUnboundVariable",
    "reportUndefinedVariable",
    "reportUnhashable",
    "reportUninitializedInstanceVariable",
    "reportUnnecessaryCast",
    "reportUnnecessaryComparison",
    "reportUnnecessaryTypeIgnoreComment",
    "reportUnreachable",
    "reportUnusedCoroutine",
    "reportUnusedExcept",
    "reportUnusedExpression",
    "reportUnusedFunction",
    "reportUnusedImport",
    "reportUnusedVariable",
};

}  // namespace

const QList<InspectionRule>& namedInspections() {
    static const auto rules = [] {
        QList<InspectionRule> result = inspectionRules();
        for (const auto& rule : kRuffRules) {
            result.append({QString::fromLatin1(rule.code), QStringLiteral("Ruff · ") + QString::fromLatin1(rule.name),
                           InspectionTarget::Python, false, InspectionTool::Ruff, rule.preview});
        }
        for (const char* code : kPyrightRules) {
            result.append({QString::fromLatin1(code), QStringLiteral("Pyright"), InspectionTarget::Python, false,
                           InspectionTool::Pyright});
        }
        return result;
    }();
    return rules;
}

const InspectionRule* findInspectionRule(const QString& code) {
    for (const auto& rule : namedInspections()) {
        if (rule.code == code) {
            return &rule;
        }
    }
    return nullptr;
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
