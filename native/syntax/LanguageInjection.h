#pragma once

#include "core/LanguageRegistry.h"
#include "core/StopToken.h"
#include "syntax/EmbeddedCode.h"
#include "syntax/HighlightQuery.h"

#include <memory>
#include <optional>

struct TSNode;

namespace je {

class HighlightRules;

std::optional<EmbeddedCode> pythonFragment(const QString& text, TSNode node, QList<int>* offsets);

// 工作執行緒使用外掛定義的快照，避免碰到主執行緒的規則快取與外掛重載。
// Worker-local rules use a snapshot of the plugins and never touch the GUI's cache during a reload.
class EmbeddedLanguages {
public:
    explicit EmbeddedLanguages(const QList<LanguageDefinition>& languages) : languages_(languages) {}

    QString fenceLanguage(QStringView info) const;
    QList<HighlightSpan> highlight(const QString& language, const QString& text, int limit, StopToken stop = {});

private:
    std::shared_ptr<const HighlightRules> rules(const QString& language);

    QList<LanguageDefinition> languages_;
    QHash<QString, std::shared_ptr<const HighlightRules>> compiled_;
};

}  // namespace je
