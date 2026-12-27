#pragma once

// 刻意不引入 Qt 標頭：Python 擴充模組要先引入 Python.h，Qt 的 slots 巨集會跟它衝突
// Deliberately free of Qt headers: the Python extension includes Python.h first, and Qt's slots
// macro clashes with it.

namespace je {

enum class ArgumentEncoding { Native, Utf8 };

/// 建立 QApplication 與主視窗並執行事件迴圈，回傳結束代碼。argv[1] 若有，是要開的資料夾或檔案。
/// Create the QApplication and the main window and run the event loop; returns the exit code.
/// argv[1], when given, is the folder or file to open.
int runApplication(int& argc, char** argv, ArgumentEncoding encoding = ArgumentEncoding::Native);

/// 版本字串 / The version string.
const char* applicationVersion();

}  // namespace je
