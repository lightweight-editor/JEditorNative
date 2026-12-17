#pragma once

#include "core/LanguageRegistry.h"
#include "syntax/TextMate.h"

namespace je {

struct PluginSyntaxSource {
    QString pluginId;
    QString directory;
    QString languageId;
    TreeSitterGrammarSpec grammar;
};

struct PluginSyntaxResult {
    std::shared_ptr<const TSTree> tree;
    LexicalStyles styles;
};

/// 原生外掛在工作執行緒載入及剖析，GUI 僅接收已完成的唯讀語法樹與上色結果。
/// Load and parse native plugin grammars on workers. The GUI receives a read-only tree and colours.
class PluginSyntax final {
public:
    static std::shared_ptr<const PluginSyntax> load(const PluginSyntaxSource& source, const std::atomic_bool& cancel);
    PluginSyntaxResult scan(const QString& text, const std::atomic_bool& cancel) const;

private:
    PluginSyntax(const TSLanguage* language, std::unique_ptr<HighlightQuery> query);
    const TSLanguage* language_;
    std::unique_ptr<HighlightQuery> query_;
};

}  // namespace je
