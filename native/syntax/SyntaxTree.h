#pragma once

#include "syntax/DocumentMirror.h"

#include <QObject>
#include <QString>

struct TSLanguage;
struct TSParser;
struct TSTree;

namespace je {

class HighlightQuery;

/// 某語言的 Tree-sitter 文法與高亮查詢，不支援時回傳空指標。
/// The Tree-sitter grammar and highlight query for a language, or null when it is not supported.
const TSLanguage* grammarFor(const QString& languageId);
const HighlightQuery* highlightQueryFor(const QString& languageId);

/// 從外掛的 DLL 載入 Tree-sitter 文法並檢查 ABI 版本；失敗時回傳空指標並寫入 error。
/// Load a Tree-sitter grammar from a plugin DLL and check its ABI version; null, with error set, on failure.
const TSLanguage* loadGrammarLibrary(const QString& libraryPath, const QString& symbol, QString* error);

/// 跟著 DocumentMirror 增量維護一棵 Tree-sitter 語法樹。
/// Maintains a Tree-sitter syntax tree incrementally, following a DocumentMirror.
///
/// Text is handed to Tree-sitter as UTF-16, so byte offsets are twice the QString positions.
class SyntaxTree : public QObject {
    Q_OBJECT

public:
    /// 超過這個長度的文件不解析，只顯示純文字 / Documents longer than this are not parsed.
    static constexpr int kMaxParsedLength = 8 * 1024 * 1024;

    SyntaxTree(DocumentMirror* mirror, const TSLanguage* language, QObject* parent = nullptr);
    ~SyntaxTree() override;

    SyntaxTree(const SyntaxTree&) = delete;
    SyntaxTree& operator=(const SyntaxTree&) = delete;

    const TSTree* tree() const { return tree_; }
    const QString& text() const { return mirror_->text(); }

signals:
    /// 這段字元範圍的語法結構變了，需要重新上色 / The structure of this character range changed.
    void rangeInvalidated(int start, int end);

private:
    void onChanged(const DocumentChange& change);
    void reparseAll();
    TSTree* parse(const TSTree* oldTree) const;

    DocumentMirror* mirror_;
    TSParser* parser_;
    TSTree* tree_ = nullptr;
};

}  // namespace je
