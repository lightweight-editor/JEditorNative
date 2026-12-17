#include "syntax/SyntaxTree.h"

#include "syntax/HighlightQuery.h"

#include <QByteArray>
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

const TSLanguage* grammarFor(const QString& languageId) {
    if (languageId == "python") {
        return tree_sitter_python();
    }
    return nullptr;
}

const HighlightQuery* highlightQueryFor(const QString& languageId) {
    if (languageId != "python") {
        return nullptr;
    }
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
