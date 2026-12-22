#include "core/FileKinds.h"

#include <QHash>
#include <QLatin1StringView>

namespace je {

namespace {

struct KindRow {
    FileKind kind;
    const char* names;
};

// 完整檔名優先於副檔名 / Whole names win over suffixes.
constexpr KindRow kNames[] = {
    {FileKind::Docker, "dockerfile containerfile docker-compose.yml docker-compose.yaml compose.yml compose.yaml .dockerignore"},
    {FileKind::Git, ".gitignore .gitattributes .gitmodules .gitkeep .mailmap"},
    {FileKind::Lock, "package-lock.json yarn.lock poetry.lock uv.lock pdm.lock pipfile.lock cargo.lock pnpm-lock.yaml"},
    {FileKind::Config, "pipfile makefile cmakelists.txt .editorconfig .env .flake8 .pylintrc .coveragerc .npmrc"},
    {FileKind::Text, "license copying authors notice changelog"},
};

constexpr KindRow kSuffixes[] = {
    {FileKind::Python, "py pyi pyw pyx pxd"},
    {FileKind::Notebook, "ipynb"},
    {FileKind::JavaScript, "js mjs cjs jsx"},
    {FileKind::TypeScript, "ts tsx mts cts"},
    {FileKind::Html, "html htm xhtml xml svg vue svelte jinja jinja2 j2 xaml ui qrc"},
    {FileKind::Css, "css scss sass less qss"},
    {FileKind::Json, "json jsonc json5 jsonl ndjson"},
    {FileKind::Config, "toml ini cfg conf yaml yml properties cmake mk env plist reg"},
    {FileKind::Markdown, "md markdown mdx rst adoc"},
    {FileKind::Text, "txt log diff patch tex"},
    {FileKind::Shell, "sh bash zsh fish ps1 psm1 bat cmd"},
    {FileKind::Image, "png jpg jpeg gif bmp webp ico tif tiff icns"},
    {FileKind::Media, "mp3 wav ogg flac mp4 mkv mov avi webm m4a"},
    {FileKind::Archive, "zip tar gz bz2 xz 7z rar whl egg jar tgz"},
    {FileKind::Database, "sql db sqlite sqlite3 db3"},
    {FileKind::Table, "csv tsv parquet xlsx xls feather"},
    {FileKind::C, "c h"},
    {FileKind::Cpp, "cpp cc cxx hpp hh hxx inl ipp"},
    {FileKind::CSharp, "cs csx"},
    {FileKind::Java, "java kt kts"},
    {FileKind::Go, "go"},
    {FileKind::Rust, "rs"},
    {FileKind::Lock, "lock"},
};

template <typename Rows>
QHash<QString, FileKind> table(const Rows& rows) {
    QHash<QString, FileKind> result;
    for (const KindRow& row : rows) {
        for (const auto name : QLatin1StringView(row.names).tokenize(u' ')) {
            result.insert(name.toString(), row.kind);
        }
    }
    return result;
}

// pytest 的預設命名規則 / pytest's default naming rule.
bool isPythonTest(const QString& name) {
    return name.startsWith(QLatin1StringView("test_")) || name.endsWith(QLatin1StringView("_test.py"))
           || name == QLatin1StringView("conftest.py");
}

}  // namespace

FileKind fileKind(const QString& fileName) {
    static const QHash<QString, FileKind> names = table(kNames);
    static const QHash<QString, FileKind> suffixes = table(kSuffixes);
    const QString name = fileName.sliced(fileName.lastIndexOf(u'/') + 1).toLower();
    if (const auto whole = names.constFind(name); whole != names.cend()) {
        return *whole;
    }
    const qsizetype dot = name.lastIndexOf(u'.');
    const FileKind kind = dot < 0 ? FileKind::Generic : suffixes.value(name.sliced(dot + 1), FileKind::Generic);
    return kind == FileKind::Python && isPythonTest(name) ? FileKind::PythonTest : kind;
}

}  // namespace je
