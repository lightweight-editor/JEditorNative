#pragma once

#include <QString>

namespace je {

/// 內嵌的 unittest／doctest 執行器的檔名；Tests 視窗靠它認出這是哪種測試 / The embedded runner's file name.
inline constexpr char kTestRunnerFileName[] = "jeditor_test_runner.py";

/// 執行器的原始碼：讀和 pytest 一樣的 --junitxml 與節點 id，所以 Tests 視窗不必分辨用的是哪一種。
/// The runner's source: it reads the same --junitxml and node ids as pytest, so the Tests window
/// does not need to tell which one runs.
const char* testRunnerSource();

/// 預覽不應建立執行器。 / A preview must not install the runner.
QString testRunnerPath();

/// 把執行器寫到暫存資料夾（內容不同才重寫）並回傳路徑；Nuitka 版不必帶額外的檔案。
/// Write the runner to the temporary folder (only when its content differs) and return its path;
/// the Nuitka build needs no extra file.
QString ensureTestRunner();

/// 直譯器的環境裡是否裝了某個套件（看 site-packages，不啟動 Python）。
/// Whether a package is installed in the interpreter's environment, judged from site-packages.
bool interpreterHasPackage(const QString& python, const QString& package);

}  // namespace je
