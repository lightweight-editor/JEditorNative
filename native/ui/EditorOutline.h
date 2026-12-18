#pragma once

#include "core/LspTypes.h"

#include <atomic>
#include <functional>
#include <memory>

class QObject;

namespace je {

class CodeEditor;
class EditorLsp;

/// 在工作執行緒準備模型與依行號排序的索引，畫面只讀取看得見的項目。
/// The worker builds a model and a line index. The view reads only the visible entries.
struct EditorOutline {
    struct Node {
        int parent = -1;
        int row = 0;
        QList<int> children;
    };

    QList<SymbolEntry> symbols;
    QList<Node> nodes;
    QList<int> roots;
    QList<int> byLine;

    int atLine(int line) const;
};

/// 每個使用者動作只保留最新一次請求。失效時停止語法樹走訪，並捨棄遲到的伺服器回覆。
/// Each action keeps its latest request. Cancellation stops local traversal and drops late server replies.
class OutlineRequest {
public:
    using Ready = std::function<void(const EditorOutline&)>;
    OutlineRequest() = default;
    ~OutlineRequest() { cancel(); }
    OutlineRequest(const OutlineRequest&) = delete;
    OutlineRequest& operator=(const OutlineRequest&) = delete;

    void start(QObject* owner, CodeEditor* editor, EditorLsp* lsp, Ready ready);
    void cancel();

private:
    std::shared_ptr<std::atomic_bool> cancelled_;
};

}  // namespace je
