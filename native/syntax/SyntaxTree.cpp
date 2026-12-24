#include "syntax/SyntaxTree.h"

#include "syntax/HighlightQuery.h"

#include <QByteArray>
#include <QDeadlineTimer>
#include <QLibrary>
#include <QLoggingCategory>

#include <tree_sitter/api.h>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <utility>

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

// 這個長度以內一次剖析完，開檔第一眼就有顏色 / Up to this length a document is parsed at once, so it opens with its colours.
constexpr qsizetype kParseAtOnceChars = 128 * 1024;
constexpr int kSliceMs = 8;

const char* readText(void* payload, std::uint32_t byte, TSPoint, std::uint32_t* bytesRead) {
    const auto* text = static_cast<const QString*>(payload);
    const std::uint32_t size = toByte(text->size());
    *bytesRead = byte < size ? size - byte : 0;
    return byte < size ? reinterpret_cast<const char*>(text->utf16()) + byte : "";
}

bool isSliceOver(TSParseState* state) {
    return static_cast<const QDeadlineTimer*>(state->payload)->hasExpired();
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
    next_.setSingleShot(true);
    next_.setInterval(0);
    connect(&next_, &QTimer::timeout, this, [this] { continueParse(false); });
    startParse();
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

const TSTree* SyntaxTree::completeTree() {
    continueParse(true);
    return tree();
}

void SyntaxTree::publish(std::shared_ptr<const TSTree> snapshot, int revision) {
    if (!parser_ && revision == mirror_->revision()) {
        snapshot_ = std::move(snapshot);
        snapshotRevision_ = revision;
        emit rangeInvalidated(0, static_cast<int>(mirror_->text().size()));
    }
}

void SyntaxTree::reparseAll() {
    if (tree_ != nullptr) {
        ts_tree_delete(std::exchange(tree_, nullptr));
    }
    startParse();
}

void SyntaxTree::startParse() {
    ts_parser_reset(parser_);
    source_ = mirror_->text();
    parsing_ = true;
    sliced_ = false;
    if (source_.size() > kMaxParsedLength) {
        finishParse(nullptr);
        return;
    }
    continueParse(source_.size() <= kParseAtOnceChars);
}

void SyntaxTree::continueParse(bool toTheEnd) {
    if (!parsing_) {
        return;
    }
    QDeadlineTimer deadline = toTheEnd ? QDeadlineTimer(QDeadlineTimer::Forever) : QDeadlineTimer(kSliceMs);
    const TSInput input{&source_, readText, TSInputEncodingUTF16LE, nullptr};
    // 被時間打斷時傳回空指標，剖析器記得做到哪裡 / Null when time ran out; the parser remembers how far it got.
    TSTree* next = ts_parser_parse_with_options(parser_, tree_, input, TSParseOptions{&deadline, isSliceOver});
    if (next == nullptr && deadline.hasExpired()) {
        sliced_ = true;
        next_.start();
        return;
    }
    finishParse(next);
}

void SyntaxTree::finishParse(TSTree* next) {
    next_.stop();
    parsing_ = false;
    source_.clear();
    TSTree* old = std::exchange(tree_, next);
    const int editedStart = std::exchange(editedStart_, -1);
    const int editedEnd = std::exchange(editedEnd_, -1);
    if (old == nullptr || next == nullptr) {
        ts_tree_delete(old);
        emit rangeInvalidated(0, static_cast<int>(mirror_->text().size()));
        return;
    }
    // 只有結構真的變了的範圍要重新上色，例如輸入三個引號之後的整段
    // Only ranges whose structure changed need recolouring, such as everything after a typed triple quote.
    std::uint32_t count = 0;
    TSRange* ranges = ts_tree_get_changed_ranges(old, next, &count);
    ts_tree_delete(old);
    for (std::uint32_t i = 0; i < count; ++i) {
        emit rangeInvalidated(static_cast<int>(ranges[i].start_byte / 2), static_cast<int>(ranges[i].end_byte / 2));
    }
    free(ranges);
    if (sliced_ && editedStart >= 0) {
        // Qt 上色這幾行時用的還是舊樹 / Qt coloured these lines with the previous tree.
        emit rangeInvalidated(editedStart, editedEnd);
    }
}

void SyntaxTree::onChanged(const DocumentChange& change) {
    if (tree_ != nullptr) {
        const TSInputEdit edit{
            toByte(change.position),
            toByte(change.position + change.removedText.size()),
            toByte(change.position + change.insertedText.size()),
            toPoint(change.start),
            toPoint(change.oldEnd),
            toPoint(change.newEnd),
        };
        ts_tree_edit(tree_, &edit);
        const int removedEnd = change.position + static_cast<int>(change.removedText.size());
        const int insertedEnd = change.position + static_cast<int>(change.insertedText.size());
        editedEnd_ = editedEnd_ >= removedEnd ? editedEnd_ + insertedEnd - removedEnd : insertedEnd;
        editedStart_ = editedStart_ < 0 ? change.position : std::min(editedStart_, change.position);
    }
    startParse();
}

}  // namespace je
