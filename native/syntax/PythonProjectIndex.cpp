#include "syntax/PythonProjectIndex.h"

#include "core/LspTypes.h"
#include "core/PathReference.h"
#include "core/ProjectScan.h"
#include "syntax/PythonProjectInternal.h"
#include "syntax/SyntaxTree.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStringDecoder>

#include <memory>
#include <optional>
#include <utility>

namespace je::py::project {
namespace {

constexpr int kMaxFiles = 3000;
constexpr int kMaxFileUnits = 256 * 1024;
constexpr int kMaxSourceUnits = 12 * 1024 * 1024;
constexpr int kMaxFileMs = 500;
constexpr int kMaxProjectMs = 20000;

bool pythonFile(const QString& path) {
    return path.endsWith(QStringLiteral(".py")) || path.endsWith(QStringLiteral(".pyw"))
           || path.endsWith(QStringLiteral(".pyi"));
}

std::optional<QString> diskText(const QString& path) {
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > kMaxFileUnits || pathKey(info.canonicalFilePath()) != pathKey(path)) {
        return {};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto bytes = file.read(kMaxFileUnits + 1);
    if (bytes.size() > kMaxFileUnits || bytes.contains('\0') || file.error() != QFile::NoError) {
        return {};
    }
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    const QString text = decoder.decode(bytes);
    return decoder.hasError() ? std::nullopt : std::optional<QString>{text};
}

// 解析後立即釋放語法樹。遇到破損程式碼時，Tree-sitter 本身也能接受中止要求。
// Discard each tree after extraction. Tree-sitter checks the same stop request during error recovery.
struct Parse {
    const QString& text;
    const std::atomic_bool& cancel;
    QDeadlineTimer deadline{kMaxFileMs};

    static const char* read(void* data, uint32_t start, TSPoint, uint32_t* size) {
        const auto& source = static_cast<Parse*>(data)->text;
        const auto total = static_cast<uint32_t>(source.size()) * kBytesPerUnit;
        *size = start < total ? total - start : 0;
        return *size ? reinterpret_cast<const char*>(source.utf16()) + start : nullptr;
    }

    static bool stop(TSParseState* state) {
        const auto* task = static_cast<Parse*>(state->payload);
        return task->cancel.load() || task->deadline.hasExpired();
    }

    using Tree = std::unique_ptr<TSTree, decltype(&ts_tree_delete)>;

    Tree run() {
        std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(), ts_parser_delete);
        if (!parser || !ts_parser_set_language(parser.get(), grammarFor(QStringLiteral("python")))) {
            return {nullptr, ts_tree_delete};
        }
        const TSInput input{this, read, TSInputEncodingUTF16LE, nullptr};
        const TSParseOptions options{this, stop};
        return {ts_parser_parse_with_options(parser.get(), nullptr, input, options), ts_tree_delete};
    }
};

class Files {
public:
    Files(const PythonSourceRequest& request, Collector& collector) : request_(request), out_(collector) {}

    void scan() {
        // 優先解析已開啟的檔案。即使內容為空，也不能再讀取被覆蓋的舊版本。
        // Open files go first. An empty buffer still shadows the previous version on disk.
        auto paths = request_.buffers.keys();
        paths.sort();
        for (const auto& path : std::as_const(paths)) {
            if (stopped()) {
                return;
            }
            accept(path, &request_.buffers.constFind(path).value());
        }
        for (const auto& path : request_.files) {
            if (stopped()) {
                return;
            }
            accept(path, nullptr);
        }
    }

private:
    bool stopped() {
        if (out_.full() || seen_.size() >= kMaxFiles || remaining_ <= 0 || deadline_.hasExpired()) {
            out_.result.limited = true;
            return true;
        }
        return false;
    }

    void skip() {
        ++out_.result.skipped;
        out_.result.limited = true;
    }

    void accept(const QString& input, const QString* buffer) {
        if (!pythonFile(input)) {
            return;
        }
        const auto& layout = request_.layout;
        const auto path = QDir::cleanPath(QDir(layout.root()).filePath(input));
        const auto key = pathKey(path);
        if (seen_.contains(key) || !folderRole(layout, QFileInfo(path).absolutePath())) {
            return;
        }
        seen_.insert(key);
        auto name = pythonModuleName(layout.importRootFor(path), path);
        if (name.isEmpty()) {
            name = QFileInfo(path).completeBaseName();
        }
        const auto text = buffer ? std::optional<QString>{*buffer} : diskText(path);
        if (!text || text->size() > kMaxFileUnits || name.size() > kMaxName || text->size() > remaining_) {
            skip();
            return;
        }
        remaining_ -= text->size();
        const auto tree = Parse{*text, out_.cancel}.run();
        if (!tree) {
            skip();
            return;
        }
        Source source{path, name, *text, {}, {}};
        out_.readModule(source, ts_tree_root_node(tree.get()));
    }

    const PythonSourceRequest& request_;
    Collector& out_;
    QDeadlineTimer deadline_{kMaxProjectMs};
    QSet<QString> seen_;
    qsizetype remaining_ = kMaxSourceUnits;
};

void connectLocal(QList<PythonEntity>& entities, const QList<Reference>& refs, const std::atomic_bool& cancel) {
    // 兩個來源根可提供同名模組。保留兩個定義，不把關聯猜到其中一個。
    // Retain both definitions in overlapping source roots, but never pick an ambiguous edge.
    QHash<QString, int> ids;
    for (int i = 0; i < entities.size(); ++i) {
        const auto& name = entities.at(i).name;
        ids.insert(name, ids.contains(name) ? -1 : i);
    }
    QSet<std::pair<int, int>> seen;
    for (const auto& ref : refs) {
        if (cancel.load()) {
            return;
        }
        const int target = ids.value(ref.name, ids.value(ref.fallback, -1));
        const auto edge = std::pair{ref.source, target};
        if (target >= 0 && ref.source != target && !seen.contains(edge)) {
            entities[ref.source].dependencies.append({target, ref.point});
            seen.insert(edge);
        }
    }
}

}  // namespace
}  // namespace je::py::project

namespace je {

PythonProject indexPythonProject(const PythonSourceRequest& request, const std::atomic_bool& cancel) {
    py::project::Collector out(cancel);
    if (!request.layout.root().isEmpty()) {
        py::project::Files(request, out).scan();
        py::project::connectLocal(out.result.modules, out.imports, cancel);
        py::project::connectLocal(out.result.classes, out.bases, cancel);
        out.routes.resolve(out.result, cancel);
        out.result.limited = out.result.limited || out.full();
    }
    if (cancel.load()) {
        PythonProject stopped;
        stopped.cancelled = true;
        return stopped;
    }
    return std::move(out.result);
}

}  // namespace je
