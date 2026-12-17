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

    QList<Snippet> forLanguage(const QString& languageId) const;
    std::optional<Snippet> find(const QString& languageId, const QString& trigger) const;

private:
    void append(const QList<Snippet>& snippets);
    qsizetype indexOf(const QString& languageId, const QString& trigger) const;

    QList<Snippet> entries_;
    QHash<QPair<QString, QString>, qsizetype> latest_;
};

}  // namespace je
