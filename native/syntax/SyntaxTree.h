#pragma once

#include "syntax/DocumentMirror.h"

#include <QObject>
#include <QString>
#include <QTimer>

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
///
/// 長文件一次只剖析幾毫秒，其餘在事件迴圈裡接著做：沒關好的三引號會讓後面整份重新剖析，1 MB 要一秒，每按一鍵就停一次。
/// 還沒做完時 tree() 是跟著編輯移動過的舊樹；需要準確結果的指令用 completeTree()。
/// A long document is parsed a few milliseconds at a time, continuing from the event loop. An open triple quote makes
/// everything after it parse again, which takes a second for 1 MB and would stop every key press. Until that is done
/// tree() is the previous tree, moved along with the edits; a command that needs the exact result uses completeTree().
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
    /// 做完剩下的剖析再傳回 / Finish any remaining parsing first.
    const TSTree* completeTree();
    bool isParsing() const { return parsing_; }
    void publish(std::shared_ptr<const TSTree> snapshot, int revision);
    const QString& text() const { return mirror_->text(); }

signals:
    /// 這段字元範圍的語法結構變了，需要重新上色 / The structure of this character range changed.
    void rangeInvalidated(int start, int end);

private:
    void onChanged(const DocumentChange& change);
    void reparseAll();
    void startParse();
    void continueParse(bool toTheEnd);
    void finishParse(TSTree* next);

    DocumentMirror* mirror_;
    TSParser* parser_;
    TSTree* tree_ = nullptr;
    /// 剖析中的文字；剖析器分段讀它，所以做完前不能變 / The text being parsed. The parser reads it piece by piece, so it
    /// must not change until the end.
    QString source_;
    bool parsing_ = false;
    bool sliced_ = false;
    /// 這次剖析涵蓋的編輯範圍，等著上色 / The span edited since the last finished parse, waiting for its colours.
    int editedStart_ = -1;
    int editedEnd_ = -1;
    QTimer next_;
    std::shared_ptr<const TSTree> snapshot_;
    int snapshotRevision_ = -1;
};

}  // namespace je
