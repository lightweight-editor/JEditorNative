// 不經 Python 的獨立執行檔，給開發與量測用；發佈的版本是 Python 啟動器加 _core 模組。
// A standalone executable without Python, for development and measurement; the shipped build is
// the Python launcher plus the _core module.
#include "app/Application.h"

int main(int argc, char** argv) {
    return je::runApplication(argc, argv);
}
