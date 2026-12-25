// 假的命令列代理：複製成 codex 之類的名稱放進 PATH。它寫下收到的參數與資料夾，然後等著，直到終端機關閉。
// A stand-in for a command-line agent, copied under a name such as codex into PATH. It writes down its arguments and folder and then waits until
// its terminal closes.

#include <cstdio>
#include <filesystem>
#include <fstream>

int main(int argc, char** argv) {
    const std::filesystem::path file = "agent-started.txt";
    {
        std::ofstream out("agent-started.part", std::ios::binary);
        for (int i = 1; i < argc; ++i) {
            out << argv[i] << '\n';
        }
    }
    std::error_code ignored;
    std::filesystem::rename("agent-started.part", file, ignored);
    while (std::getchar() != EOF) {
    }
    return 0;
}
