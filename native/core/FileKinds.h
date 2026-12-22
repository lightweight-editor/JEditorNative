#pragma once

#include <QString>

namespace je {

/// 檔案的種類，決定專案樹、分頁與搜尋結果顯示的圖示。
/// What kind of file a name stands for; it picks the icon in the project tree, tabs and search results.
enum class FileKind {
    Generic,
    Python,
    PythonTest,
    Notebook,
    JavaScript,
    TypeScript,
    Html,
    Css,
    Json,
    Config,
    Markdown,
    Text,
    Shell,
    Image,
    Media,
    Archive,
    Database,
    Table,
    C,
    Cpp,
    CSharp,
    Java,
    Go,
    Rust,
    Docker,
    Git,
    Lock,
};

/// 只看檔名，不碰磁碟 / Judged from the name alone; the disk is never touched.
FileKind fileKind(const QString& fileName);

}  // namespace je
