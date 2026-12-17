#include "syntax/SyntaxTree.h"

#include "syntax/HighlightQuery.h"

#include "core/LanguageRegistry.h"

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QLibrary>
#include <QLoggingCategory>

#include <tree_sitter/api.h>

#include <cstdlib>
#include <memory>

#include "PythonHighlightsQuery.inc"

extern "C" const TSLanguage* tree_sitter_python(void);

Q_LOGGING_CATEGORY(lcSyntax, "jeditor.syntax")

namespace je {

namespace {

TSPoint toPoint(TextPoint point) {
    return {static_cast<std::uint32_t>(point.row), static_cast<std::uint32_t>(point.column) * 2};
}

std::uint32_t toByte(qsizetype position) {
    return static_cast<std::uint32_t>(position) * 2;
}

}  // namespace

const TSLanguage* loadGrammarLibrary(const QString& libraryPath, const QString& symbol, QString* error) {
    // 文法 DLL 載入後一直留著：TSLanguage 指標指向它的靜態資料
    // A grammar DLL stays loaded: the TSLanguage pointer points into its static data.
    auto* library = new QLibrary(libraryPath);
    using LanguageFunction = const TSLanguage* (*)();
    const auto function = reinterpret_cast<LanguageFunction>(library->resolve(symbol.toLatin1().constData()));
    if (function == nullptr) {
        if (error != nullptr) {
            *error = library->errorString();
        }
        delete library;
        return nullptr;
    }
    const TSLanguage* language = function();
    const std::uint32_t version = language != nullptr ? ts_language_abi_version(language) : 0;
    if (version < TREE_SITTER_MIN_COMPATIBLE_LANGUAGE_VERSION || version > TREE_SITTER_LANGUAGE_VERSION) {
        if (error != nullptr) {
            *error = QStringLiteral("%1: ABI version %2 is outside %3-%4")
                         .arg(libraryPath)
                         .arg(version)
                         .arg(TREE_SITTER_MIN_COMPATIBLE_LANGUAGE_VERSION)
                         .arg(TREE_SITTER_LANGUAGE_VERSION);
        }
        // 版本不合時不卸載：卸載後指標失效，而這種情形很少見 / Not unloaded on a mismatch; this is rare.
        return nullptr;
    }
    return language;
}

namespace {

// 外掛文法與它的查詢，依語言快取；載入失敗也記下，不會每開一個分頁就重試
// Plugin grammars and their queries, cached per language; failures are cached too, so a failing
// grammar is not retried for every tab.
struct PluginGrammar {
    const TSLanguage* language = nullptr;
    std::unique_ptr<HighlightQuery> query;
};

const PluginGrammar& pluginGrammar(const QString& languageId) {
    static QHash<QString, std::shared_ptr<PluginGrammar>> cache;
    auto it = cache.find(languageId);
    if (it != cache.end()) {
        return **it;
    }
    auto grammar = std::make_shared<PluginGrammar>();
    const LanguageDefinition* definition = LanguageRegistry::instance().byId(languageId);
    if (definition != nullptr && !definition->treeSitter.isEmpty()) {
        QString error;
        grammar->language = loadGrammarLibrary(definition->treeSitter.library, definition->treeSitter.symbol, &error);
        QFile queryFile(definition->treeSitter.highlights);
        if (grammar->language != nullptr && queryFile.open(QIODevice::ReadOnly)) {
            grammar->query = HighlightQuery::create(grammar->language, queryFile.readAll(), &error);
        }
        if (grammar->language == nullptr || !grammar->query) {
            qCWarning(lcSyntax, "Grammar for %s unavailable: %s", qUtf8Printable(languageId), qUtf8Printable(error));
            grammar->language = nullptr;
        }
    }
    return **cache.insert(languageId, grammar);
}

const HighlightQuery* pythonQuery() {
    // 查詢只編譯一次，所有 Python 分頁共用
    // Compiled once and shared by every Python tab.
    static const std::unique_ptr<HighlightQuery> query = [] {
        QByteArray source(kPythonHighlightsGrammar);
        source.append('\n').append(kPythonHighlightsExtra);
        QString error;
        std::unique_ptr<HighlightQuery> compiled = HighlightQuery::create(tree_sitter_python(), source, &error);
        if (!compiled) {
            qCWarning(lcSyntax, "Python highlight query failed to compile: %s", qUtf8Printable(error));
        }
        return compiled;
    }();
    return query.get();
}

}  // namespace

const TSLanguage* grammarFor(const QString& languageId) {
    if (languageId == "python") {
        return tree_sitter_python();
    }
    return languageId.isEmpty() ? nullptr : pluginGrammar(languageId).language;
}

const HighlightQuery* highlightQueryFor(const QString& languageId) {
    if (languageId == "python") {
        return pythonQuery();
    }
    return languageId.isEmpty() ? nullptr : pluginGrammar(languageId).query.get();
}

SyntaxTree::SyntaxTree(DocumentMirror* mirror, const TSLanguage* language, QObject* parent)
    : QObject(parent), mirror_(mirror), parser_(ts_parser_new()) {
    ts_parser_set_language(parser_, language);
    connect(mirror_, &DocumentMirror::changed, this, &SyntaxTree::onChanged);
    connect(mirror_, &DocumentMirror::reset, this, &SyntaxTree::reparseAll);
    tree_ = parse(nullptr);
}

SyntaxTree::~SyntaxTree() {
    if (tree_ != nullptr) {
        ts_tree_delete(tree_);
    }
    ts_parser_delete(parser_);
}

TSTree* SyntaxTree::parse(const TSTree* oldTree) const {
    const QString& text = mirror_->text();
    if (text.size() > kMaxParsedLength) {
        return nullptr;
    }
    return ts_parser_parse_string_encoding(parser_, oldTree, reinterpret_cast<const char*>(text.utf16()),
                                           toByte(text.size()), TSInputEncodingUTF16LE);
}

void SyntaxTree::reparseAll() {
    if (tree_ != nullptr) {
        ts_tree_delete(tree_);
    }
    tree_ = parse(nullptr);
    emit rangeInvalidated(0, static_cast<int>(mirror_->text().size()));
}

void SyntaxTree::onChanged(const DocumentChange& change) {
    if (tree_ == nullptr) {
        reparseAll();
        return;
    }
    const TSInputEdit edit{
        toByte(change.position),
        toByte(change.position + change.removedText.size()),
        toByte(change.position + change.insertedText.size()),
        toPoint(change.start),
        toPoint(change.oldEnd),
        toPoint(change.newEnd),
    };
    ts_tree_edit(tree_, &edit);
    TSTree* newTree = parse(tree_);
    if (newTree == nullptr) {
        reparseAll();
        return;
    }
    // 只有結構真的變了的範圍要重新上色，例如輸入三個引號之後的整段
    // Only ranges whose structure changed need recolouring, such as everything after a typed triple quote.
    std::uint32_t count = 0;
    TSRange* ranges = ts_tree_get_changed_ranges(tree_, newTree, &count);
    ts_tree_delete(tree_);
    tree_ = newTree;
    for (std::uint32_t i = 0; i < count; ++i) {
        emit rangeInvalidated(static_cast<int>(ranges[i].start_byte / 2), static_cast<int>(ranges[i].end_byte / 2));
    }
    free(ranges);
}

}  // namespace je
