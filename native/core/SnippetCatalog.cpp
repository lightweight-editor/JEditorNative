#include "core/SnippetCatalog.h"

#include "core/PluginFiles.h"
#include "core/PluginRegistry.h"

#include <algorithm>

namespace je {
namespace {

constexpr qint64 kFileLimit = 512 * 1024;
constexpr qint64 kPluginsLimit = 2 * 1024 * 1024;
constexpr int kMaxFiles = 128;
constexpr int kMaxPluginEntries = 2048;

}  // namespace

SnippetCatalog::SnippetCatalog() {
    append(builtInSnippets());
}

void SnippetCatalog::append(const QList<Snippet>& snippets) {
    for (const auto& snippet : snippets) {
        latest_.insert({snippet.language, snippet.trigger}, entries_.size());
        entries_.append(snippet);
    }
}

qsizetype SnippetCatalog::indexOf(const QString& languageId, const QString& trigger) const {
    // 使用者定義排在最後。通用與語言專屬的同名範本也依這個順序覆寫。
    // Later sources win even when one trigger is global and the other language-specific.
    return std::max(latest_.value({languageId, trigger}, -1), latest_.value({{}, trigger}, -1));
}

std::optional<Snippet> SnippetCatalog::find(const QString& languageId, const QString& trigger) const {
    const auto index = indexOf(languageId, trigger);
    if (index < 0) {
        return std::nullopt;
    }
    return entries_.at(index);
}

QList<Snippet> SnippetCatalog::forLanguage(const QString& languageId) const {
    QList<Snippet> result;
    for (qsizetype i = 0; i < entries_.size(); ++i) {
        const auto& entry = entries_.at(i);
        if ((entry.language.isEmpty() || entry.language == languageId) && indexOf(languageId, entry.trigger) == i) {
            result.append(entry);
        }
    }
    return result;
}

SnippetCatalog SnippetCatalog::load(const QList<PluginContribution>& sources, const QString& userPath,
                                   const std::atomic_bool& cancel) {
    SnippetCatalog result;
    qsizetype remaining = kMaxPluginEntries;
    qint64 bytesLeft = kPluginsLimit;
    int files = 0;
    for (const auto& source : sources) {
        if (cancel || bytesLeft == 0 || remaining == 0 || ++files > kMaxFiles) {
            break;
        }
        const auto bytes = readPluginFile(source.file, std::min(bytesLeft, kFileLimit), nullptr);
        bytesLeft -= bytes.size();
        const auto rows = parseSnippets(bytes, source.language).mid(0, remaining);
        remaining -= rows.size();
        result.append(rows);
    }
    if (!cancel) {
        result.append(parseSnippets(readPluginFile(userPath, kFileLimit, nullptr)));
    }
    return result;
}

}  // namespace je
