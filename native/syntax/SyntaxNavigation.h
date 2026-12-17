#pragma once

#include "core/LspTypes.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>
#include <optional>

struct TSTree;

template <typename T>
class QFutureWatcher;

namespace je {

/// 一段連續的行（含頭尾）/ A run of lines, both ends included.
struct LineSpan {
    int first = 0;
    int last = 0;
    friend bool operator==(const LineSpan&, const LineSpan&) = default;
};

/// Move Statement Up/Down：游標所在的敘述與它上（或下）一個同層敘述的行範圍；沒有可換的時回傳空值。
/// Move Statement Up/Down: the lines of the statement at a line and of its previous (or next)
/// sibling statement in the same block; nothing when there is no sibling to swap with.
std::optional<std::pair<LineSpan, LineSpan>> statementSwap(const TSTree* tree, int line, int direction);

/// 兩段要對調的文字範圍（UTF-16 位置，左閉右開）/ Two text ranges to swap (UTF-16 positions, end exclusive).
struct ElementSwap {
    int firstStart = 0;
    int firstEnd = 0;
    int secondStart = 0;
    int secondEnd = 0;
};

/// Move Element Left/Right：游標所在的引數、參數或清單項目與它左（或右）邊的那一個。
/// Move Element Left/Right: the argument, parameter or collection item at a position and the one to
/// its left (or right).
std::optional<ElementSwap> elementSwap(const TSTree* tree, int position, int direction);

/// 專案裡的一個類別或函式 / A class or function somewhere in the project.
struct ProjectSymbol {
    QString name;
    QString container;
    int kind = 0;
    QString path;
    int line = 0;
    int column = 0;
};

/// 用 Tree-sitter 掃一段 Python 原始碼裡的類別與函式（含所屬類別名稱）。
/// The classes and functions of a piece of Python source, with their enclosing class, via Tree-sitter.
QList<ProjectSymbol> scanPythonSymbols(const QString& text, const QString& path);

/// 沒有語言伺服器（或伺服器不支援 workspace/symbol）時給 Go to Class／Go to Symbol 用的符號索引。
/// 第一次用到才在背景執行緒建立；存檔後標成過期，下次用到時重建。
/// The symbol index Go to Class and Go to Symbol fall back on when no server offers workspace/symbol.
/// It is built on a worker thread only when first needed, marked stale on save and rebuilt on next use.
class SymbolIndex : public QObject {
    Q_OBJECT

public:
    static constexpr qint64 kMaxFileSize = 1024 * 1024;

    explicit SymbolIndex(QObject* parent = nullptr);
    ~SymbolIndex() override;

    /// 需要時開始建立；已經是最新的就立刻回傳 true / Start building if needed; true when already current.
    bool ensure(const QString& root, const QStringList& relativeFiles);
    void markStale();
    bool isReady() const { return ready_ && !stale_; }
    const QList<ProjectSymbol>& symbols() const { return symbols_; }

signals:
    void ready();
    void cancelled();

private:
    void cancelRunning();

    QString root_;
    QList<ProjectSymbol> symbols_;
    bool ready_ = false;
    bool stale_ = true;
    std::shared_ptr<std::atomic_bool> cancel_;
    QFutureWatcher<QList<ProjectSymbol>>* watcher_ = nullptr;
};

}  // namespace je
