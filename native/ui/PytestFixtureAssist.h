#pragma once

#include "core/LspTypes.h"
#include "syntax/PytestFixtures.h"

#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QString>

#include <functional>
#include <optional>

class QTimer;

namespace je {

class CodeEditor;
class LspManager;

// PyCharm 的 pytest fixture 支援：語言伺服器不懂 fixture 注入，這裡在工作執行緒用 Tree-sitter 補上跳到定義、補全、
// 說明、尋找使用處與「找不到 fixture」的弱警告。每個請求都帶情境物件，物件消失（分頁關閉、查詢取消）就不回呼。
// PyCharm's pytest fixture support: language servers do not understand fixture injection, so Tree-sitter on a worker
// adds go to definition, completion, documentation, Find Usages and the "fixture not found" weak warning. Every request
// carries a context object, and no callback runs once it is gone (a closed tab, a cancelled lookup).

/// 游標處是測試或 fixture 函式的 fixture 參數時在工作執行緒解析它（最近的勝出）並回傳 true；否則回傳 false，呼叫端
/// 立刻改問語言伺服器。handler 收到空值表示不是已知的 fixture。
/// When the position is a fixture parameter of a test or fixture function, resolve it on a worker (the closest wins)
/// and return true; otherwise return false so the caller asks the language server at once. An empty result means no
/// known fixture.
bool requestPytestFixture(CodeEditor* editor, const QString& root, int position, QObject* context,
                          std::function<void(const std::optional<PytestFixture>&)> handler);

/// 游標在測試或 fixture 函式的參數列、正要輸入參數名稱時的位置 / The slot when the caret is at a parameter name in a
/// test or fixture function's parameter list.
std::optional<PytestSlot> pytestCompletionSlot(const CodeEditor* editor, int position);
/// 在工作執行緒列出看得到的 fixture，格式是 LSP 的 CompletionItem 陣列 / List the visible fixtures on a worker, as an
/// array of LSP CompletionItems.
void requestPytestCompletions(const CodeEditor* editor, const QString& root, const PytestSlot& slot, QObject* context,
                              std::function<void(const QJsonArray&)> handler);

/// 游標在 fixture 函式名稱上時的 fixture / The fixture whose function name is at the caret.
std::optional<PytestFixture> pytestFixtureAtCaret(const CodeEditor* editor);
/// 在工作執行緒找出參數用到這個 fixture 的測試；context 消失時掃描也會停止。
/// Find the tests whose parameters use this fixture, on a worker; the scan stops once context is gone.
void findPytestFixtureUsages(const PytestFixture& fixture, const QString& root, const QStringList& files,
                             const QHash<QString, QString>& buffers, QObject* context,
                             std::function<void(const QList<LspLocation>&)> handler);

/// 測試檔與 conftest.py 裡「找不到 fixture」的弱警告，和其他來源的診斷合併。
/// The "fixture not found" weak warning in test files and conftest.py, merged with the other diagnostics.
class PytestFixtureInspection final : public QObject {
    Q_OBJECT

public:
    /// 診斷的來源名稱，用來與其他診斷分開 / The diagnostics' source, which tells them apart from the others.
    static constexpr char kDiagnosticSource[] = "pytest";

    PytestFixtureInspection(CodeEditor* editor, LspManager* manager, QObject* parent);

private:
    bool applies() const;
    void schedule();
    void run();
    void publish(const QList<PytestProblem>& problems);
    void merge();

    CodeEditor* editor_;
    LspManager* manager_;
    QTimer* delay_;
    QList<Diagnostic> diagnostics_;
    /// 每次檢查加一，舊的結果不會蓋掉新的 / Bumped on every check, so a late result never replaces a newer one.
    quint64 serial_ = 0;
};

}  // namespace je
