#pragma once

#include "syntax/DocumentMirror.h"

#include <QObject>
#include <QString>

#include <memory>

struct TSLanguage;
struct TSParser;
struct TSTree;

namespace je {

class HighlightQuery;

/// 同步提供內建語法。原生外掛只有在開啟相符的檔案時才由工作執行緒載入。
/// Synchronous access to built-in grammars. A worker loads native plugins only for matching files.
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

    /// 傳入空文法時只接受背景剖析的快照 / A null language selects worker-published snapshots.
    SyntaxTree(DocumentMirror* mirror, const TSLanguage* language, QObject* parent = nullptr);
    ~SyntaxTree() override;

    SyntaxTree(const SyntaxTree&) = delete;
    SyntaxTree& operator=(const SyntaxTree&) = delete;

    const TSTree* tree() const;
    void publish(std::shared_ptr<const TSTree> snapshot, int revision);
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
    std::shared_ptr<const TSTree> snapshot_;
    int snapshotRevision_ = -1;
};

}  // namespace je
