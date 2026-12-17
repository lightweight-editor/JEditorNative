#pragma once

#include <QString>

namespace je {

/// 把一段程式碼整理成 Python 互動直譯器吃得下的輸入（PyCharm 的 Execute Selection in Python Console）：
/// 去掉共同縮排與空白行（互動模式下空白行會提早結束區塊），每個縮排區塊結束後補一個空白行，
/// 最後以 \r 結尾的每一行就像使用者按 Enter。
/// Turn code into input the interactive Python interpreter accepts (PyCharm's Execute Selection in
/// Python Console): drop the common indentation and blank lines (which end a block early in
/// interactive mode), add a blank line after each indented block, and end every line with \r as if
/// the user pressed Enter.
QString prepareConsoleInput(const QString& code);

}  // namespace je
