#pragma once

#include <QList>
#include <QString>

struct TSTree;

namespace je {

/// 一個外層的類別或函式定義 / One enclosing class or function definition.
struct ScopeHeader {
    int line = 0;
    int endLine = 0;
    QString name;
    bool isClass = false;
};

/// 包住這一行的類別與函式，由外到內（導覽列與固定行用）。標頭那一行本身也算在範圍內。
/// The classes and functions enclosing a line, outermost first (for breadcrumbs and sticky lines).
/// The header line itself counts as inside.
QList<ScopeHeader> pythonScopeChain(const TSTree* tree, const QString& text, int line);

/// 模組層級的定義與類別成員的起始行（含裝飾器），畫方法分隔線用。
/// The first lines (decorators included) of module-level definitions and class members, for method
/// separators.
QList<int> pythonDefinitionLines(const TSTree* tree);

/// 行號區的執行標記（PyCharm 的 PyLineMarkerProvider）：main 區塊、測試函式與測試類別。
/// The gutter run markers (PyCharm's PyLineMarkerProvider): the main block, test functions and test classes.
struct RunMarker {
    enum class Kind { Main, TestFunction, TestClass };
    int line = 0;
    Kind kind = Kind::Main;
    QString name;
    /// pytest 節點路徑中檔名之後的部分，例如 "TestApp::test_run" / The pytest node path after the file name.
    QString nodePath;
};

/// 找出執行標記；測試只在 isTestFile（test_*.py、*_test.py）或類別繼承 TestCase 時標出。
/// Find the run markers; tests are marked only in a test file (test_*.py, *_test.py) or in classes
/// deriving from TestCase.
QList<RunMarker> pythonRunMarkers(const TSTree* tree, const QString& text, bool isTestFile);

}  // namespace je
