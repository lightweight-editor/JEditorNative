#include "syntax/SyntaxTree.h"

#include "syntax/HighlightQuery.h"

#include <QByteArray>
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
    QLibrary library(libraryPath);
    library.setLoadHints(QLibrary::PreventUnloadHint);
    using LanguageFunction = const TSLanguage* (*)();
    const auto function = reinterpret_cast<LanguageFunction>(library.resolve(symbol.toLatin1().constData()));
    if (function == nullptr) {
        if (error != nullptr) {
            *error = library.errorString();
        }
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
    return languageId == QStringLiteral("python") ? tree_sitter_python() : nullptr;
}

const HighlightQuery* highlightQueryFor(const QString& languageId) {
    return languageId == QStringLiteral("python") ? pythonQuery() : nullptr;
}

SyntaxTree::SyntaxTree(DocumentMirror* mirror, const TSLanguage* language, QObject* parent)
    : QObject(parent), mirror_(mirror), parser_(language ? ts_parser_new() : nullptr) {
    if (!parser_) {
        return;
    }
    ts_parser_set_language(parser_, language);
    connect(mirror_, &DocumentMirror::changed, this, &SyntaxTree::onChanged);
    connect(mirror_, &DocumentMirror::reset, this, &SyntaxTree::reparseAll);
    tree_ = parse(nullptr);
}

SyntaxTree::~SyntaxTree() {
    if (tree_ != nullptr) {
        ts_tree_delete(tree_);
    }
    if (parser_) {
        ts_parser_delete(parser_);
    }
}

const TSTree* SyntaxTree::tree() const {
    if (parser_) {
        return tree_;
    }
    return snapshotRevision_ == mirror_->revision() ? snapshot_.get() : nullptr;
}

void SyntaxTree::publish(std::shared_ptr<const TSTree> snapshot, int revision) {
    if (!parser_ && revision == mirror_->revision()) {
        snapshot_ = std::move(snapshot);
        snapshotRevision_ = revision;
        emit rangeInvalidated(0, static_cast<int>(mirror_->text().size()));
    }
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
