#include "syntax/SyntaxNavigation.h"

#include "core/BackgroundTasks.h"

#include "syntax/SyntaxOutline.h"
#include "syntax/SyntaxTree.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSet>
#include <QStringDecoder>
#include <QtConcurrent/QtConcurrentRun>

#include <tree_sitter/api.h>

#include <cstring>

namespace je {

namespace {

constexpr int kKindClass = 5;
constexpr int kMaxClimb = 200;

bool typeIs(TSNode node, const char* type) {
    return std::strcmp(ts_node_type(node), type) == 0;
}

bool isStatementList(TSNode node) {
    return typeIs(node, "block") || typeIs(node, "module");
}

bool isCollection(TSNode node) {
    static const QSet<QByteArray> types = {"argument_list", "parameters", "list", "tuple", "set", "dictionary",
                                           "expression_list", "pattern_list", "lambda_parameters", "type_parameter"};
    const char* type = ts_node_type(node);
    return types.contains(QByteArray::fromRawData(type, static_cast<qsizetype>(std::strlen(type))));
}

LineSpan spanOf(TSNode node) {
    const int first = static_cast<int>(ts_node_start_point(node).row);
    int last = static_cast<int>(ts_node_end_point(node).row);
    // 結尾剛好落在下一行行首（例如區塊結束）時不算那一行 / An end at column 0 of the next line does not count it.
    if (last > first && ts_node_end_point(node).column == 0) {
        --last;
    }
    return {first, last};
}

TSNode nodeAtLine(const TSTree* tree, int line) {
    const TSNode root = ts_tree_root_node(tree);
    const uint32_t row = static_cast<uint32_t>(line);
    // 從那一行的第一個具名子節點找起 / Start from the first named node on that line.
    TSNode node = ts_node_named_descendant_for_point_range(root, {row, 0}, {row, 0});
    for (int climb = 0; climb < kMaxClimb && !ts_node_is_null(node); ++climb) {
        if (static_cast<int>(ts_node_start_point(node).row) == line && !ts_node_is_null(ts_node_parent(node))
            && isStatementList(ts_node_parent(node))) {
            return node;
        }
        node = ts_node_parent(node);
    }
    return TSNode{};
}

TSNode firstNodeOnLine(const TSTree* tree, int line) {
    // 那一行最左邊的敘述：往右掃描直到找到一個節點 / The leftmost statement on the line, scanning right.
    const TSNode root = ts_tree_root_node(tree);
    for (uint32_t column = 0; column < static_cast<uint32_t>(kMaxClimb) * 2; column += 2) {
        TSNode node = ts_node_named_descendant_for_point_range(root, {static_cast<uint32_t>(line), column},
                                                               {static_cast<uint32_t>(line), column});
        while (!ts_node_is_null(node) && !ts_node_is_null(ts_node_parent(node)) && !isStatementList(ts_node_parent(node))) {
            node = ts_node_parent(node);
        }
        // 只要從這一行開始的敘述；外層的 def 這類不算 / Only a statement starting on this line, not an enclosing def.
        if (!ts_node_is_null(node) && !isStatementList(node) && static_cast<int>(ts_node_start_point(node).row) == line) {
            return node;
        }
    }
    return TSNode{};
}

}  // namespace

std::optional<std::pair<LineSpan, LineSpan>> statementSwap(const TSTree* tree, int line, int direction) {
    if (tree == nullptr) {
        return std::nullopt;
    }
    TSNode node = nodeAtLine(tree, line);
    if (ts_node_is_null(node)) {
        node = firstNodeOnLine(tree, line);
    }
    if (ts_node_is_null(node) || isStatementList(node)) {
        return std::nullopt;
    }
    const TSNode sibling = direction < 0 ? ts_node_prev_named_sibling(node) : ts_node_next_named_sibling(node);
    if (ts_node_is_null(sibling)) {
        return std::nullopt;
    }
    return std::make_pair(spanOf(node), spanOf(sibling));
}

std::optional<ElementSwap> elementSwap(const TSTree* tree, int position, int direction) {
    if (tree == nullptr) {
        return std::nullopt;
    }
    const uint32_t byte = static_cast<uint32_t>(position) * 2;
    TSNode node = ts_node_named_descendant_for_byte_range(ts_tree_root_node(tree), byte, byte);
    for (int climb = 0; climb < kMaxClimb && !ts_node_is_null(node); ++climb) {
        const TSNode parent = ts_node_parent(node);
        if (ts_node_is_null(parent)) {
            break;
        }
        if (isCollection(parent) && !typeIs(node, "comment")) {
            TSNode sibling = direction < 0 ? ts_node_prev_named_sibling(node) : ts_node_next_named_sibling(node);
            while (!ts_node_is_null(sibling) && typeIs(sibling, "comment")) {
                sibling = direction < 0 ? ts_node_prev_named_sibling(sibling) : ts_node_next_named_sibling(sibling);
            }
            if (ts_node_is_null(sibling)) {
                return std::nullopt;
            }
            const TSNode left = direction < 0 ? sibling : node;
            const TSNode right = direction < 0 ? node : sibling;
            return ElementSwap{static_cast<int>(ts_node_start_byte(left) / 2), static_cast<int>(ts_node_end_byte(left) / 2),
                               static_cast<int>(ts_node_start_byte(right) / 2), static_cast<int>(ts_node_end_byte(right) / 2)};
        }
        node = parent;
    }
    return std::nullopt;
}

QList<ProjectSymbol> scanPythonSymbols(const QString& text, const QString& path) {
    const TSLanguage* grammar = grammarFor(QStringLiteral("python"));
    if (grammar == nullptr || text.size() > SyntaxTree::kMaxParsedLength) {
        return {};
    }
    TSParser* parser = ts_parser_new();
    ts_parser_set_language(parser, grammar);
    TSTree* tree = ts_parser_parse_string_encoding(parser, nullptr, reinterpret_cast<const char*>(text.utf16()),
                                                   static_cast<uint32_t>(text.size()) * 2, TSInputEncodingUTF16LE);
    QList<ProjectSymbol> result;
    // 以深度為索引的類別名稱鏈：方法的所屬就是它外層的類別 / A chain of class names by depth: a method's container.
    QStringList chain;
    for (const SymbolEntry& entry : syntaxSymbols(tree, text)) {
        while (chain.size() > entry.depth) {
            chain.removeLast();
        }
        while (chain.size() < entry.depth) {
            chain.append(QString());
        }
        QStringList parts = chain;
        parts.removeAll(QString());
        result.append({entry.name, parts.join(u'.'), entry.kind, path, entry.position.line, entry.position.character});
        chain.append(entry.kind == kKindClass ? entry.name : QString());
    }
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    return result;
}

SymbolIndex::SymbolIndex(QObject* parent) : QObject(parent) {}

SymbolIndex::~SymbolIndex() {
    cancelRunning();
}

void SymbolIndex::markStale() {
    stale_ = true;
    symbols_.clear();
    if (watcher_) {
        cancelRunning();
        emit cancelled();
    }
}

void SymbolIndex::cancelRunning() {
    if (cancel_) {
        cancel_->store(true);
    }
    if (watcher_ != nullptr) {
        watcher_->disconnect(this);
        watcher_->cancel();
        watcher_->deleteLater();
        watcher_ = nullptr;
    }
}

bool SymbolIndex::ensure(const QString& root, const QStringList& relativeFiles) {
    if (root == root_ && isReady()) {
        return true;
    }
    if (watcher_ != nullptr && root == root_) {
        return false;
    }
    cancelRunning();
    symbols_.clear();
    root_ = root;
    stale_ = false;
    ready_ = false;
    cancel_ = std::make_shared<std::atomic_bool>(false);
    watcher_ = new QFutureWatcher<QList<ProjectSymbol>>(this);
    BackgroundTasks::instance().watch(watcher_, tr("Indexing symbols…"), [this, job = watcher_] {
        if (watcher_ == job) {
            markStale();
        }
    });
    connect(watcher_, &QFutureWatcher<QList<ProjectSymbol>>::finished, this, [this] {
        symbols_ = watcher_->result();
        ready_ = true;
        watcher_->deleteLater();
        watcher_ = nullptr;
        emit ready();
    });
    const std::shared_ptr<std::atomic_bool> cancel = cancel_;
    watcher_->setFuture(QtConcurrent::run([root, relativeFiles, cancel](QPromise<QList<ProjectSymbol>>& promise) {
        const int total = static_cast<int>(relativeFiles.size());
        promise.setProgressRange(0, total);
        int processed = 0;
        const QDir directory(root);
        QList<ProjectSymbol> all;
        for (const QString& relative : relativeFiles) {
            if (cancel->load()) {
                return;
            }
            promise.setProgressValue(processed++);
            if (!relative.endsWith(QStringLiteral(".py")) && !relative.endsWith(QStringLiteral(".pyi"))) {
                continue;
            }
            const auto path = directory.filePath(relative);
            QFile file(path);
            if (file.size() > kMaxFileSize || !file.open(QIODevice::ReadOnly)) {
                continue;
            }
            all.append(scanPythonSymbols(QStringDecoder(QStringDecoder::Utf8).decode(file.readAll()), path));
        }
        promise.setProgressValue(total);
        promise.addResult(std::move(all));
    }));
    return false;
}

}  // namespace je
