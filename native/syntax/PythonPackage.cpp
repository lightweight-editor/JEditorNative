#include "syntax/PythonPackage.h"

#include "core/RefactorPlan.h"
#include "syntax/SyntaxTree.h"

#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QStringConverter>

#include <tree_sitter/api.h>

#include <cstring>
#include <memory>

namespace je {

namespace {

using Kind = RefactorOperation::Kind;
constexpr int kMaxFileBytes = 1024 * 1024;
constexpr int kMaxRelativeImports = 4096;

RefactorResult failure(const QString& message) {
    RefactorResult result;
    result.error = message;
    return result;
}

int packageDepth(const QString& root, const QString& file) {
    QDir current = QFileInfo(file).absoluteDir();
    int depth = 0;
    while (QFileInfo(current.filePath(QStringLiteral("__init__.py"))).isFile()) {
        ++depth;
        if (pathKey(current.absolutePath()) == pathKey(root) || !current.cdUp()) {
            break;
        }
    }
    return depth;
}

bool onlyInit(const QString& folder) {
    QDirIterator it(folder, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    return it.hasNext() && it.nextFileInfo().fileName() == QStringLiteral("__init__.py") && !it.hasNext();
}

bool nextNode(TSTreeCursor* cursor) {
    if (ts_tree_cursor_goto_first_child(cursor)) {
        return true;
    }
    while (!ts_tree_cursor_goto_next_sibling(cursor)) {
        if (!ts_tree_cursor_goto_parent(cursor)) {
            return false;
        }
    }
    return true;
}

// 只改 Tree-sitter 辨識到的匯入前綴，字串、註解和原始換行維持不變。
// Edit only import prefixes recognized by Tree-sitter. Leave strings, comments and line endings intact.
std::optional<QList<int>> relativeImports(const QByteArray& bytes, int depth, bool toPackage, const std::atomic_bool& cancel) {
    if (!bytes.contains("from")) {
        return QList<int>{};
    }
    const auto parser = std::unique_ptr<TSParser, decltype(&ts_parser_delete)>(ts_parser_new(), ts_parser_delete);
    ts_parser_set_language(parser.get(), grammarFor(QStringLiteral("python")));
    const auto tree = std::unique_ptr<TSTree, decltype(&ts_tree_delete)>(
        ts_parser_parse_string(parser.get(), nullptr, bytes.constData(), static_cast<uint32_t>(bytes.size())), ts_tree_delete);
    if (!tree || ts_node_has_error(ts_tree_root_node(tree.get()))) {
        return {};
    }
    QList<int> positions;
    TSTreeCursor cursor = ts_tree_cursor_new(ts_tree_root_node(tree.get()));
    bool valid = true;
    do {
        const TSNode node = ts_tree_cursor_current_node(&cursor);
        if (std::strcmp(ts_node_type(node), "import_prefix") != 0) {
            continue;
        }
        const int start = static_cast<int>(ts_node_start_byte(node));
        const int length = static_cast<int>(ts_node_end_byte(node)) - start;
        if (length > depth || length <= (toPackage ? 0 : 1) || positions.size() >= kMaxRelativeImports
            || QByteArrayView(bytes).sliced(start, length).count('.') != length) {
            valid = false;
            break;
        }
        positions.append(start);
    } while (!cancel.load() && nextNode(&cursor));
    ts_tree_cursor_delete(&cursor);
    return valid && !cancel.load() ? std::optional(positions) : std::nullopt;
}

bool adjustImports(RefactorResult& result, const RefactorRequest& request, const QByteArray& raw, bool toPackage,
                   const std::atomic_bool& cancel) {
    const auto offsets = relativeImports(raw, packageDepth(request.root, request.path), toPackage, cancel);
    if (!offsets || offsets->isEmpty()) {
        return offsets.has_value();
    }
    RefactorOperation edit{Kind::Write, request.path};
    edit.version = result.sourceVersion;
    edit.bytes.reserve(raw.size() + offsets->size());
    int position = 0;
    for (const int offset : *offsets) {
        edit.bytes.append(raw.constData() + position, offset - position);
        if (toPackage) {
            edit.bytes.append('.');
        }
        position = offset + (toPackage ? 0 : 1);
    }
    edit.bytes.append(raw.constData() + position, raw.size() - position);
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    edit.before = normalizeLineBreaks(decoder(raw));
    if (decoder.hasError() || edit.bytes.size() > kMaxFileBytes) {
        return false;
    }
    edit.text = normalizeLineBreaks(QString::fromUtf8(edit.bytes));
    edit.edit = minimalEdit(edit.before, edit.text);
    edit.linesBefore = edit.linesAfter = static_cast<int>(edit.before.count(u'\n')) + 1;
    result.operations.append(std::move(edit));
    return true;
}

}  // namespace

RefactorResult moduleConversion(const RefactorRequest& request, const std::atomic_bool& cancel) {
    const bool toPackage = request.kind == QStringLiteral("to_package");
    const QFileInfo source(request.path);
    const QString folder = toPackage ? source.dir().filePath(source.completeBaseName()) : source.absolutePath();
    const QString module = folder + QStringLiteral(".py");
    const QString init = QDir(folder).filePath(QStringLiteral("__init__.py"));
    const QString target = toPackage ? init : module;
    const QString name = QFileInfo(folder).fileName();
    static const QRegularExpression identifier(QStringLiteral(R"(^[_\p{L}][_\p{L}\p{N}]*$)"));
    if (!identifier.match(name).hasMatch() || name == QStringLiteral("__init__") || request.path != (toPackage ? module : init)
        || !refactorPathAllowed(request.root, request.path) || !refactorPathAllowed(request.root, folder)
        || !refactorPathAllowed(request.root, target) || !source.isFile()) {
        return failure(QObject::tr("Choose a regular Python module or package."));
    }
    if (QFileInfo::exists(toPackage ? folder : module)) {
        return failure(QObject::tr("Save the source and ensure the destination is neither open nor occupied."));
    }
    if (!toPackage && !onlyInit(folder)) {
        return failure(QObject::tr("Only packages containing just __init__.py can become modules."));
    }
    QFile file(request.path);
    const auto bytes = file.open(QIODevice::ReadOnly) ? file.read(kMaxFileBytes + 1) : QByteArray();
    RefactorResult result;
    result.sourceVersion = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    if (!file.isOpen() || file.error() != QFile::NoError || bytes.size() > kMaxFileBytes || cancel.load()
        || !adjustImports(result, request, bytes, toPackage, cancel)) {
        return failure(QObject::tr("Check file access and use absolute imports before converting."));
    }
    if (toPackage) {
        result.operations.append({Kind::MakeDirectory, folder});
    }
    RefactorOperation move{Kind::Move, request.path, target};
    move.version = result.sourceVersion;
    result.operations.append(std::move(move));
    if (!toPackage) {
        RefactorOperation remove{Kind::Remove, folder};
        remove.tree.emplace().insert(QStringLiteral("__init__.py"), result.sourceVersion);
        result.operations.append(std::move(remove));
    }
    result.description = QObject::tr("Convert %1 to %2").arg(request.path, target);
    return result;
}

}  // namespace je
