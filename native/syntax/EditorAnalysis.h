#pragma once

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
};

struct EditorAnalysis {
    static constexpr int kMaxIssues = 100;
    QList<SpellingIssue> issues;
};

EditorAnalysis analyzeEditor(const AnalysisSnapshot& input, std::stop_token stop = {});

}  // namespace je
