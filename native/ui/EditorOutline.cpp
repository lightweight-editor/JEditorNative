#include "ui/EditorOutline.h"

#include "syntax/SyntaxOutline.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"

#include <QFutureWatcher>
#include <QPointer>
#include <QtConcurrentRun>

#include <tree_sitter/api.h>

#include <algorithm>
#include <utility>

namespace je {
namespace {

using Tree = std::shared_ptr<TSTree>;
using Token = std::shared_ptr<std::atomic_bool>;

EditorOutline buildOutline(QList<SymbolEntry> symbols, const std::atomic_bool& stop) {
    EditorOutline result;
    QList<int> parents;
    result.symbols = std::move(symbols);
    result.nodes.reserve(result.symbols.size());
    result.byLine.reserve(result.symbols.size());
    for (int id = 0; id < result.symbols.size(); ++id) {
        if (stop.load(std::memory_order_relaxed)) {
            return {};
        }
        const int depth = std::max(0, result.symbols.at(id).depth);
        while (parents.size() > depth) {
            parents.removeLast();
        }
        const int parent = parents.isEmpty() ? -1 : parents.last();
        auto& children = parent < 0 ? result.roots : result.nodes[parent].children;
        const int row = static_cast<int>(children.size());
        children.append(id);
        result.nodes.append({parent, row, {}});
        result.byLine.append(id);
        parents.append(id);
    }
    const auto before = [&result](int left, int right) {
        return result.symbols.at(left).position.line < result.symbols.at(right).position.line;
    };
    if (!std::is_sorted(result.byLine.cbegin(), result.byLine.cend(), before)) {
        std::stable_sort(result.byLine.begin(), result.byLine.end(), before);
    }
    return result;
}

struct Source {
    QPointer<QObject> owner;
    QPointer<CodeEditor> editor;
    QString path;
    QString language;
    int revision;
    QPointer<EditorLsp> server;
    quint64 generation;
    Token stop;

    bool current() const {
        return !stop->load() && owner && editor && editor->textRevision() == revision && editor->filePath() == path
               && editor->languageId() == language && (!generation || (server && server->sessionGeneration() == generation));
    }

    void prepare(QList<SymbolEntry> symbols, OutlineRequest::Ready ready, Tree tree = {}) const {
        if (!current()) {
            return;
        }
        auto* watcher = new QFutureWatcher<EditorOutline>(owner);
        QObject::connect(watcher, &QFutureWatcherBase::finished, owner, [source = *this, watcher, ready = std::move(ready)] {
            watcher->deleteLater();
            if (source.current()) {
                ready(watcher->future().takeResult());
            }
        });
        const QString text = tree ? editor->currentText() : QString();
        watcher->setFuture(QtConcurrent::run([tree = std::move(tree), text, stop = stop, symbols = std::move(symbols)]() mutable {
            if (tree) {
                symbols = syntaxSymbols(tree.get(), text, stop.get());
            }
            return buildOutline(std::move(symbols), *stop);
        }));
    }
};

}  // namespace

int EditorOutline::atLine(int line) const {
    const auto it = std::upper_bound(byLine.cbegin(), byLine.cend(), line, [this](int wanted, int id) {
        return wanted < symbols.at(id).position.line;
    });
    return it == byLine.cbegin() ? -1 : *std::prev(it);
}

void OutlineRequest::cancel() {
    if (cancelled_) {
        cancelled_->store(true);
        cancelled_.reset();
    }
}

void OutlineRequest::start(QObject* owner, CodeEditor* editor, EditorLsp* lsp, Ready ready) {
    cancel();
    if (!owner || !editor || editor->isLargeFile()) {
        return;
    }
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    const bool remote = lsp && lsp->canListSymbols();
    Source source{owner, editor, editor->filePath(), editor->languageId(), editor->textRevision(), lsp,
                  remote ? lsp->sessionGeneration() : 0, cancelled_};
    if (remote) {
        lsp->requestSymbols([source, ready = std::move(ready)](const QList<SymbolEntry>& entries) {
            source.prepare(entries, ready);
        });
        return;
    }
    const auto* syntax = editor->syntaxTree();
    Tree snapshot;
    if (syntax && syntax->tree()) {
        snapshot.reset(ts_tree_copy(syntax->tree()), ts_tree_delete);
    }
    source.prepare({}, std::move(ready), std::move(snapshot));
}

}  // namespace je
