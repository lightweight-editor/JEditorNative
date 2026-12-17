#pragma once

#include "core/LanguageRegistry.h"
#include "syntax/EmbeddedCode.h"
#include "syntax/HighlightQuery.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>
#include <stop_token>

struct TSTree;

namespace je {

class HighlightRules;

struct SpellingIssue {
    int start = 0;
    QString word;
    QStringList suggestions;
};

struct DefinitionSite {
    int line = 0;
    int column = 0;
    int position = 0;
};

struct AnalysisSnapshot {
    static constexpr int kMaxChars = 128 * 1024;

    QString path;
    QString language;
    QString text;
    int revision = 0;
    std::shared_ptr<const TSTree> tree;
    std::shared_ptr<const HighlightRules> rules;
    QSet<QString> accepted;
    bool spelling = true;
    bool injections = true;
    bool methodSeparators = false;
    bool codeVision = false;
    QList<LanguageDefinition> languages;
};

struct EditorAnalysis {
    static constexpr int kMaxIssues = 100;
    static constexpr int kMaxFragments = 256;
    static constexpr int kMaxTokens = 512;
    QList<DefinitionSite> definitions;
    QList<int> separators;
    QList<SpellingIssue> issues;
    QList<EmbeddedCode> fragments;
    QList<HighlightSpan> tokens;
};

EditorAnalysis analyzeEditor(const AnalysisSnapshot& input, std::stop_token stop = {});

}  // namespace je
