#include "core/EditorViewOptions.h"

#include "core/EditorGuides.h"

#include <QStringList>

#include <algorithm>

namespace je {

namespace {

constexpr char kRightMargin[] = "editor/rightMargin";
constexpr char kVisualGuides[] = "editor/visualGuides";
constexpr char kShowWhitespace[] = "editor/showWhitespace";
constexpr char kShowLineNumbers[] = "editor/showLineNumbers";
constexpr char kIndentGuides[] = "editor/indentGuides";
constexpr char kMethodSeparators[] = "editor/methodSeparators";
constexpr char kBreadcrumbs[] = "editor/breadcrumbs";
constexpr char kStickyLines[] = "editor/stickyLines";
constexpr char kMinimap[] = "editor/minimap";
constexpr char kStickyLineLimit[] = "editor/stickyLineLimit";
constexpr char kInlayHints[] = "editor/inlayHints";
constexpr char kSemanticColors[] = "editor/semanticColors";
constexpr char kInlayTypes[] = "editor/inlayTypes";
constexpr char kInlayParameters[] = "editor/inlayParameters";
constexpr char kRunGutter[] = "editor/runGutter";
constexpr char kSpelling[] = "editor/spelling";
constexpr char kInjections[] = "editor/injections";
constexpr char kCodeVision[] = "editor/codeVision";
constexpr char kAcceptedWords[] = "editor/acceptedWords";
constexpr int kMaxStickyLines = 10;

bool flag(const QSettings& settings, const char* key, bool fallback) {
    return settings.value(QLatin1StringView(key), fallback).toBool();
}

}  // namespace

EditorViewOptions loadEditorViewOptions(const QSettings& settings) {
    const EditorViewOptions defaults;
    EditorViewOptions options;
    options.rightMargin = std::max(0, settings.value(QLatin1StringView(kRightMargin), defaults.rightMargin).toInt());
    options.visualGuides = parseGuideColumns(settings.value(QLatin1StringView(kVisualGuides)).toString());
    options.showWhitespace = flag(settings, kShowWhitespace, defaults.showWhitespace);
    options.showLineNumbers = flag(settings, kShowLineNumbers, defaults.showLineNumbers);
    options.indentGuides = flag(settings, kIndentGuides, defaults.indentGuides);
    options.methodSeparators = flag(settings, kMethodSeparators, defaults.methodSeparators);
    options.breadcrumbs = flag(settings, kBreadcrumbs, defaults.breadcrumbs);
    options.stickyLines = flag(settings, kStickyLines, defaults.stickyLines);
    options.stickyLineLimit = std::clamp(settings.value(QLatin1StringView(kStickyLineLimit), defaults.stickyLineLimit).toInt(),
                                         1, kMaxStickyLines);
    options.inlayHints = flag(settings, kInlayHints, defaults.inlayHints);
    options.inlayTypes = flag(settings, kInlayTypes, defaults.inlayTypes);
    options.inlayParameters = flag(settings, kInlayParameters, defaults.inlayParameters);
    options.runGutter = flag(settings, kRunGutter, defaults.runGutter);
    options.spelling = flag(settings, kSpelling, defaults.spelling);
    options.injections = flag(settings, kInjections, defaults.injections);
    options.codeVision = flag(settings, kCodeVision, defaults.codeVision);
    options.semanticColors = flag(settings, kSemanticColors, defaults.semanticColors);
    options.minimap = flag(settings, kMinimap, defaults.minimap);
    options.acceptedWords = settings.value(QLatin1StringView(kAcceptedWords)).toStringList();
    return options;
}

void saveEditorViewOptions(QSettings& settings, const EditorViewOptions& options) {
    QStringList guides;
    for (const int column : options.visualGuides) {
        guides.append(QString::number(column));
    }
    settings.setValue(QLatin1StringView(kRightMargin), options.rightMargin);
    settings.setValue(QLatin1StringView(kVisualGuides), guides.join(QStringLiteral(", ")));
    settings.setValue(QLatin1StringView(kShowWhitespace), options.showWhitespace);
    settings.setValue(QLatin1StringView(kShowLineNumbers), options.showLineNumbers);
    settings.setValue(QLatin1StringView(kIndentGuides), options.indentGuides);
    settings.setValue(QLatin1StringView(kMethodSeparators), options.methodSeparators);
    settings.setValue(QLatin1StringView(kBreadcrumbs), options.breadcrumbs);
    settings.setValue(QLatin1StringView(kStickyLines), options.stickyLines);
    settings.setValue(QLatin1StringView(kMinimap), options.minimap);
    settings.setValue(QLatin1StringView(kStickyLineLimit), options.stickyLineLimit);
    settings.setValue(QLatin1StringView(kInlayHints), options.inlayHints);
    settings.setValue(QLatin1StringView(kInlayTypes), options.inlayTypes);
    settings.setValue(QLatin1StringView(kInlayParameters), options.inlayParameters);
    settings.setValue(QLatin1StringView(kRunGutter), options.runGutter);
    settings.setValue(QLatin1StringView(kSpelling), options.spelling);
    settings.setValue(QLatin1StringView(kInjections), options.injections);
    settings.setValue(QLatin1StringView(kCodeVision), options.codeVision);
    settings.setValue(QLatin1StringView(kSemanticColors), options.semanticColors);
    settings.setValue(QLatin1StringView(kAcceptedWords), options.acceptedWords);
}

}  // namespace je
