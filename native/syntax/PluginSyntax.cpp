#include "syntax/PluginSyntax.h"

#include "core/PluginFiles.h"
#include "syntax/SyntaxTree.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QThreadPool>

#include <tree_sitter/api.h>

#include <algorithm>

namespace je {
namespace {

constexpr qint64 kMaxQueryBytes = 256 * 1024;
constexpr qint64 kMaxLibraryBytes = 64 * 1024 * 1024;

bool stillInstalled(const PluginSyntaxSource& source) {
    const auto userRoot = PluginRegistry::userPluginDirectory();
    const auto root = pluginChild(userRoot, QDir(userRoot).relativeFilePath(source.directory));
    if (root.isEmpty() || PluginRegistry::disabledIds().contains(source.pluginId)) {
        return false;
    }
    const auto manifest = pluginChild(root, QStringLiteral("plugin.json"));
    const auto bytes = readPluginFile(manifest, kMaxPluginManifestBytes, nullptr);
    const auto plugin = parsePluginManifest(bytes, root, false, nullptr);
    if (!plugin || plugin->id != source.pluginId) {
        return false;
    }
    for (const auto& language : parseLanguages(*plugin)) {
        const auto& grammar = language.treeSitter;
        if (language.id == source.languageId && grammar.library == source.grammar.library
            && grammar.symbol == source.grammar.symbol && grammar.highlights == source.grammar.highlights) {
            return true;
        }
    }
    return false;
}

struct Parse {
    const QString& text;
    const std::atomic_bool& cancel;
    QDeadlineTimer deadline{kMaxLexicalMs};

    bool stopped() const { return cancel.load() || deadline.hasExpired(); }

    static const char* read(void* data, std::uint32_t start, TSPoint, std::uint32_t* size) {
        const auto& self = *static_cast<const Parse*>(data);
        const auto total = static_cast<std::uint32_t>(self.text.size()) * 2;
        if (start >= total || self.stopped()) {
            *size = 0;
            return nullptr;
        }
        *size = total - start;
        return reinterpret_cast<const char*>(self.text.utf16()) + start;
    }

    static bool progress(TSParseState* state) {
        return static_cast<Parse*>(state->payload)->stopped();
    }

    std::shared_ptr<const TSTree> run(const TSLanguage* language) {
        std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(), ts_parser_delete);
        if (!parser || !ts_parser_set_language(parser.get(), language)) {
            return {};
        }
        const TSInput input{this, read, TSInputEncodingUTF16LE, nullptr};
        const TSParseOptions options{this, progress};
        auto* tree = ts_parser_parse_with_options(parser.get(), nullptr, input, options);
        if (!tree) {
            return {};
        }
        return std::shared_ptr<const TSTree>(tree, [](TSTree* owned) {
            QThreadPool::globalInstance()->start([owned] { ts_tree_delete(owned); });
        });
    }
};

}  // namespace

PluginSyntax::PluginSyntax(const TSLanguage* language, std::unique_ptr<HighlightQuery> query)
    : language_(language), query_(std::move(query)) {}

std::shared_ptr<const PluginSyntax> PluginSyntax::load(const PluginSyntaxSource& source, const std::atomic_bool& cancel) {
    if (cancel.load() || source.grammar.isEmpty() || !stillInstalled(source)) {
        return {};
    }
    const auto& grammar = source.grammar;
    const QFileInfo library(grammar.library);
    static const QRegularExpression symbol(QStringLiteral(R"(\A[A-Za-z_][A-Za-z_0-9]{0,127}\z)"));
    if (!symbol.match(grammar.symbol).hasMatch() || !QLibrary::isLibrary(grammar.library)
        || !library.isFile() || pluginLink(library) || library.size() > kMaxLibraryBytes) {
        return {};
    }
    // 查詢不存在或超過預算時，不需執行外掛的原生入口。
    // Missing and oversized queries do not warrant executing a native entry point.
    const auto bytes = readPluginFile(grammar.highlights, kMaxQueryBytes, nullptr);
    if (bytes.isEmpty() || cancel.load()) {
        return {};
    }
    QString error;
    const auto* language = loadGrammarLibrary(grammar.library, grammar.symbol, &error);
    if (!language || cancel.load()) {
        return {};
    }
    auto query = HighlightQuery::create(language, bytes, &error);
    if (!query || cancel.load()) {
        return {};
    }
    return std::shared_ptr<const PluginSyntax>(new PluginSyntax(language, std::move(query)));
}

PluginSyntaxResult PluginSyntax::scan(const QString& text, const std::atomic_bool& cancel) const {
    if (cancel.load() || text.size() > kMaxLexicalUnits) {
        return {};
    }
    Parse task{text, cancel};
    auto tree = task.run(language_);
    if (!tree || task.stopped()) {
        return {};
    }
    const auto spans = query_->spans(tree.get(), text, 0, static_cast<int>(text.size()), [&task] { return task.stopped(); });
    LexicalStyles styles(text.size(), TokenStyle::None);
    qsizetype remaining = kMaxLexicalUnits * 16;
    for (const auto& span : spans) {
        remaining -= span.end - span.start;
        if (remaining < 0 || task.stopped()) {
            break;
        }
        if (span.start >= 0 && span.end > span.start && span.end <= styles.size()) {
            std::fill(styles.begin() + span.start, styles.begin() + span.end, span.style);
        }
    }
    return {std::move(tree), std::move(styles)};
}

}  // namespace je
