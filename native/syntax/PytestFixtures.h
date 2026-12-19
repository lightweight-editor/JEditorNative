#pragma once

#include "core/LspTypes.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>

#include <atomic>
#include <optional>

struct TSTree;

namespace je {

/// 一個 pytest fixture：@pytest.fixture／@fixture 裝飾的函式（name= 改名後的名稱），或 pytest 內建的 fixture。
/// One pytest fixture: a function decorated with @pytest.fixture or @fixture (under its name= override), or one of
/// pytest's built-in fixtures.
struct PytestFixture {
    QString name;
    QString function;
    /// 內建的 fixture 沒有檔案 / A built-in fixture has no file.
    QString file;
    /// 函式名稱的位置（行從 0 起算，欄以 UTF-16 計）/ Where the function name is (0-based line, UTF-16 column).
    int line = -1;
    int column = 0;
    /// 定義在類別裡時是最內層類別的名稱 / The innermost class when defined in one.
    QString className;
    QString scope = QStringLiteral("function");
    bool autouse = false;
    /// 單行的裝飾器原文，例如 @pytest.fixture(scope="module") / The decorator on one line.
    QString decorator;
    QString signature;
    QString doc;

    bool isBuiltin() const { return file.isEmpty(); }
};

/// 一個檔案能提供給 pytest 的內容 / What one file offers pytest.
struct PytestModule {
    /// 依文件順序 / In document order.
    QList<PytestFixture> fixtures;
    /// import 綁定的名稱：被匯入的 fixture 也看得到 / Names bound by imports: an imported fixture is visible too.
    QSet<QString> imported;
    /// pytest_plugins、pytest_generate_tests、import * 或模組層級的 parametrize：fixture 可能來自看不到的地方。
    /// pytest_plugins, pytest_generate_tests, import * or a module-level parametrize: fixtures may come from elsewhere.
    bool opaque = false;
};

struct PytestParameter {
    QString name;
    /// 字元位置與行欄 / Character offsets and line and column.
    int start = 0;
    int end = 0;
    int line = 0;
    int column = 0;
};

/// 一個測試函式或 fixture 函式（模組或類別層級）/ A test or fixture function at module or class level.
struct PytestFunction {
    QString name;
    QString className;
    int line = -1;
    bool test = false;
    bool fixture = false;
    QString fixtureName;
    /// 其他裝飾器（mock.patch、hypothesis…）或類別的基底可能注入引數時為 false
    /// False when other decorators (mock.patch, hypothesis…) or the class's bases may inject arguments.
    bool injectable = true;
    /// parametrize 與 usefixtures 說明的名稱 / Names explained by parametrize and usefixtures.
    QStringList explained;
    /// 可能是 fixture 的參數：沒有預設值，不含 self、cls 與 *args / Parameters that can be fixtures: no default, no
    /// self, cls or *args.
    QList<PytestParameter> parameters;
};

/// 游標所在的 fixture 參數 / The fixture parameter at the caret.
struct PytestReference {
    PytestFunction function;
    PytestParameter parameter;
};

/// 參數列裡正在輸入參數名稱的位置（補全用）/ A parameter-name position inside a parameter list, for completion.
struct PytestSlot {
    int start = 0;
    QString className;
    QStringList present;
    /// 所在函式本身是 fixture 時的名稱 / The function's own fixture name when it is a fixture.
    QString ownFixture;
};

/// 一個從測試看得到的所有 fixture，最近的在前 / Every fixture a test can see, nearest first.
struct PytestScope {
    QString file;
    QList<PytestFixture> fixtures;
    QSet<QString> imported;
    bool opaque = false;
};

/// 找不到的 fixture（弱警告）/ A fixture that cannot be found (a weak warning).
struct PytestProblem {
    QString name;
    int line = 0;
    int column = 0;
    int length = 0;
};

/// pytest 預設收集的測試檔：test_*.py 或 *_test.py / pytest's default test files: test_*.py or *_test.py.
bool isPytestTestFile(const QString& path);
bool isPytestConftest(const QString& path);
/// 常用的內建 fixture 與簡短說明 / The well-known built-in fixtures, with short docs.
const QList<PytestFixture>& builtinPytestFixtures();

PytestModule readPytestModule(const TSTree* tree, const QString& text, const QString& file);
/// 自己解析（工作執行緒用）/ Parses the text itself, for workers.
PytestModule readPytestModule(const QString& text, const QString& file);
QList<PytestFunction> pytestFunctions(const TSTree* tree, const QString& text, const QString& file);

/// 游標在測試或 fixture 函式的參數名稱上時的參照 / The reference when the caret is on a test or fixture parameter.
std::optional<PytestReference> pytestParameterAt(const TSTree* tree, const QString& text, int position, const QString& file);
/// 游標在 fixture 函式名稱上時的 fixture（Find Usages 用）/ The fixture whose function name is at the caret.
std::optional<PytestFixture> pytestFixtureDefinitionAt(const TSTree* tree, const QString& text, int position,
                                                       const QString& file);
/// 只看文字，未完成的程式碼也能用 / Text only, so it works on incomplete code.
std::optional<PytestSlot> pytestParameterSlot(const QString& text, int position, const QString& file);

/// 從檔案所在資料夾往上到專案根目錄的 conftest.py，最近的在前（讀檔案系統，只在工作執行緒用）。
/// The conftest.py files from the file's folder up to the project root, nearest first (touches the disk: workers only).
QStringList conftestChain(const QString& file, const QString& root);

/// 依檔案大小與修改時間快取每個檔案的 fixture；可在多個執行緒共用。
/// Caches each file's fixtures by size and modification time; safe to share between threads.
class PytestFixtureCache {
public:
    static PytestFixtureCache& shared();
    /// 已開啟的檔案用 buffers 裡未存檔的內容，不快取 / Open files use the unsaved text in buffers, uncached.
    PytestModule module(const QString& path, const QHash<QString, QString>& buffers = {});
    void clear();

private:
    struct Entry {
        QDateTime modified;
        qint64 size = -1;
        PytestModule module;
    };
    QMutex mutex_;
    QHash<QString, Entry> entries_;
};

/// 目前的模組（含類別的 fixture）、往上的 conftest.py、內建 fixture / The current module (class fixtures included),
/// the conftest.py files upwards, then the built-ins.
PytestScope pytestScope(const QString& file, const QString& root, const PytestModule& current, PytestFixtureCache& cache,
                        const QHash<QString, QString>& buffers = {});
/// 最近的勝出：類別、模組、最近的 conftest.py、內建。selfLine 排除 fixture 自己（覆寫同名的上層 fixture 時）。
/// The closest wins: class, module, nearest conftest.py, built-ins. selfLine skips the requesting fixture itself (when it
/// overrides an outer fixture of the same name).
std::optional<PytestFixture> resolvePytestFixture(const PytestScope& scope, const QString& name, const QString& className,
                                                  int selfLine = -1);
/// 每個名稱一個，依解析順序 / One per name, in resolution order.
QList<PytestFixture> pytestCandidates(const PytestScope& scope, const QString& className);
/// Quick Documentation 的純文字 / The plain text of Quick Documentation.
QString describePytestFixture(const PytestFixture& fixture, const QString& root);

/// 專案中參數解析到這個 fixture 的位置；files 相對於 root / The parameters in the project that resolve to this fixture;
/// files are relative to root.
QList<LspLocation> pytestFixtureUsages(const PytestFixture& target, const QString& root, const QStringList& files,
                                       const QHash<QString, QString>& buffers, PytestFixtureCache& cache,
                                       const std::atomic_bool& cancel);
/// 保守的「找不到 fixture」檢查：有 pytest_plugins、未知的外掛或可能注入引數的裝飾器時不報。
/// A conservative "fixture not found" check: silent with pytest_plugins, unknown plugins or decorators that may inject
/// arguments.
QList<PytestProblem> unknownPytestFixtures(const QString& text, const QString& file, const QString& root,
                                           PytestFixtureCache& cache);

}  // namespace je
