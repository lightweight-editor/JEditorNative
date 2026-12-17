#pragma once

#include "core/Snippets.h"

#include <QHash>

#include <atomic>
#include <optional>

namespace je {

struct PluginContribution;

class SnippetCatalog {
public:
    SnippetCatalog();
    static SnippetCatalog load(const QList<PluginContribution>& sources, const QString& userPath, const std::atomic_bool& cancel);

    QList<Snippet> forLanguage(const QString& languageId, SnippetMode mode = SnippetMode::Insert) const;
    std::optional<Snippet> find(const QString& languageId, const QString& trigger, SnippetMode mode = SnippetMode::Insert) const;

private:
    void append(const QList<Snippet>& snippets);
    qsizetype indexOf(const QString& languageId, const QString& trigger, SnippetMode mode) const;

    QList<Snippet> entries_;
    using Index = QHash<QPair<QString, QString>, qsizetype>;
    Index insertions_;
    Index wrappers_;
};

}  // namespace je
