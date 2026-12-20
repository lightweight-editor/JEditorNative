#include "syntax/PytestFixtures.h"

#include "syntax/PythonIntentions.h"
#include "syntax/PythonNodes.h"

#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

namespace je {

namespace {

constexpr qsizetype kMaxFileChars = 1024 * 1024;
constexpr int kMaxDepth = 64;
constexpr qsizetype kMaxSignatureChars = 300;
constexpr qsizetype kMaxDocChars = 4000;
constexpr int kMaxSlotLookback = 4000;
constexpr int kMaxDecoratorLines = 12;

// 一個類別對方法的影響：名稱、是否會被收集、是否可能注入引數、parametrize／usefixtures 的名稱
// What a class means for its methods: its name, whether it is collected, whether arguments may be injected, and the
// names its parametrize and usefixtures marks explain.
struct ClassContext {
    QString name;
    bool testClass = false;
    bool injectable = true;
    QStringList explained;
};

// 模組裡和 pytest 有關的匯入 / The module's pytest-related imports.
struct Imports {
    QSet<QString> pytestModules{QStringLiteral("pytest"), QStringLiteral("_pytest")};
    QSet<QString> fixtureNames;
    QSet<QString> bound;
    bool star = false;
};

struct Walk {
    const QString& text;
    QString file;
    bool testFile = false;
    Imports imports;
    PytestModule* module = nullptr;
    QList<PytestFunction>* functions = nullptr;
};

// 一個裝飾器：被呼叫的名稱（去掉空白）與呼叫節點（沒有呼叫時為空）
// One decorator: the callee's dotted name without spaces, and the call node (null when not called).
struct Decorator {
    QString target;
    TSNode call{};
};

QString compact(const QString& text) {
    QString result;
    result.reserve(text.size());
    for (const QChar ch : text) {
        if (!ch.isSpace()) {
            result.append(ch);
        }
    }
    return result;
}

int columnOf(TSNode node) {
    return static_cast<int>(ts_node_start_point(node).column) / py::kBytesPerUnit;
}

int lineOf(TSNode node) {
    return static_cast<int>(ts_node_start_point(node).row);
}

Decorator readDecorator(const QString& text, TSNode decorator) {
    for (const TSNode child : py::namedChildren(decorator)) {
        if (py::is(child, "comment")) {
            continue;
        }
        if (py::is(child, "call")) {
            return {compact(py::textOf(text, py::field(child, "function"))), child};
        }
        return {compact(py::textOf(text, child)), {}};
    }
    return {};
}

// 字串常值的內容；f 字串、位元組字串、串接的字串不算 / A plain string literal's content; f-strings, bytes and
// concatenations do not count.
std::optional<QString> literal(const QString& text, TSNode node) {
    if (!py::is(node, "string") || ts_node_has_error(node)) {
        return {};
    }
    const QList<TSNode> parts = py::namedChildren(node);
    if (parts.size() < 2 || !py::is(parts.first(), "string_start") || !py::is(parts.last(), "string_end")) {
        return {};
    }
    for (const TSNode part : parts) {
        if (py::is(part, "interpolation")) {
            return {};
        }
    }
    const QString prefix = py::textOf(text, parts.first()).toLower();
    if (prefix.contains(u'f') || prefix.contains(u'b')) {
        return {};
    }
    return text.mid(py::endOf(parts.first()), py::startOf(parts.last()) - py::endOf(parts.first()));
}

TSNode keywordValue(const QString& text, TSNode call, const char* name) {
    for (const TSNode argument : py::namedChildren(py::field(call, "arguments"))) {
        if (py::is(argument, "keyword_argument") && py::textOf(text, py::field(argument, "name")) == QLatin1String(name)) {
            return py::field(argument, "value");
        }
    }
    return {};
}

QList<TSNode> positionals(TSNode call) {
    QList<TSNode> result;
    for (const TSNode argument : py::namedChildren(py::field(call, "arguments"))) {
        if (py::is(argument, "keyword_argument") || py::is(argument, "list_splat") || py::is(argument, "dictionary_splat")) {
            break;
        }
        if (!py::is(argument, "comment")) {
            result.append(argument);
        }
    }
    return result;
}

bool isFixtureDecorator(const Imports& imports, const QString& target) {
    if (imports.fixtureNames.contains(target)) {
        return true;
    }
    const QStringList segments = target.split(u'.');
    const QString& last = segments.last();
    if (last != QLatin1String("fixture") && last != QLatin1String("yield_fixture")) {
        return false;
    }
    if (segments.size() == 1) {
        return !imports.bound.contains(target);
    }
    // pytest_asyncio.fixture 之類的外掛裝飾器也算 / Plugin decorators such as pytest_asyncio.fixture count too.
    return segments.first().startsWith(QLatin1String("pytest")) || imports.pytestModules.contains(segments.first());
}

bool isMark(const QString& target) {
    const QStringList segments = target.split(u'.');
    return segments.size() >= 2 && segments.at(segments.size() - 2) == QLatin1String("mark");
}

// parametrize 的參數名稱："a, b"、("a", "b") 或 ["a"]；無法靜態讀出時為空值
// The names of a parametrize: "a, b", ("a", "b") or ["a"]; nothing when they cannot be read statically.
std::optional<QStringList> parametrizeNames(const QString& text, TSNode call) {
    const QList<TSNode> arguments = positionals(call);
    TSNode names = arguments.isEmpty() ? keywordValue(text, call, "argnames") : arguments.first();
    if (const auto single = literal(text, names)) {
        QStringList result;
        for (const QString& part : single->split(u',')) {
            if (!part.trimmed().isEmpty()) {
                result.append(part.trimmed());
            }
        }
        return result;
    }
    if (!py::is(names, "tuple") && !py::is(names, "list")) {
        return {};
    }
    QStringList result;
    for (const TSNode element : py::namedChildren(names)) {
        const auto name = literal(text, element);
        if (!name) {
            return {};
        }
        result.append(name->trimmed());
    }
    return result;
}

// 讀一個 mark：parametrize／usefixtures 的名稱加入 explained；讀不出時回傳 false
// Read one mark: parametrize and usefixtures names go to explained; false when they cannot be read.
bool readMark(const QString& text, const Decorator& decorator, QStringList& explained) {
    const QString kind = decorator.target.section(u'.', -1);
    if (kind == QLatin1String("parametrize")) {
        std::optional<QStringList> names;
        if (!ts_node_is_null(decorator.call)) {
            names = parametrizeNames(text, decorator.call);
        }
        if (names) {
            explained += *names;
        }
        return names.has_value();
    }
    if (kind == QLatin1String("usefixtures") && !ts_node_is_null(decorator.call)) {
        for (const TSNode argument : positionals(decorator.call)) {
            if (const auto name = literal(text, argument)) {
                explained.append(*name);
            }
        }
    }
    return true;
}

QList<TSNode> decoratorsOf(TSNode definition) {
    const TSNode parent = ts_node_parent(definition);
    QList<TSNode> result;
    if (py::is(parent, "decorated_definition")) {
        for (const TSNode child : py::namedChildren(parent)) {
            if (py::is(child, "decorator")) {
                result.append(child);
            }
        }
    }
    return result;
}

// inspect.cleandoc 的做法：第一行去空白，其餘行去掉共同縮排，前後空行去掉
// As inspect.cleandoc does: trim the first line, drop the common indentation of the rest, and trim blank lines.
qsizetype leadingSpaces(const QString& line) {
    qsizetype count = 0;
    while (count < line.size() && line.at(count).isSpace()) {
        ++count;
    }
    return count;
}

QString cleanDoc(const QString& raw) {
    QStringList lines = QString(raw).remove(u'\r').split(u'\n');
    qsizetype indent = -1;
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QString& line = lines.at(i);
        if (!line.trimmed().isEmpty() && (indent < 0 || leadingSpaces(line) < indent)) {
            indent = leadingSpaces(line);
        }
    }
    lines[0] = lines.first().trimmed();
    for (qsizetype i = 1; i < lines.size(); ++i) {
        lines[i] = lines.at(i).trimmed().isEmpty() ? QString() : lines.at(i).mid(std::max<qsizetype>(indent, 0));
    }
    while (!lines.isEmpty() && lines.first().trimmed().isEmpty()) {
        lines.removeFirst();
    }
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) {
        lines.removeLast();
    }
    return lines.join(u'\n').left(kMaxDocChars);
}

QString docstring(const QString& text, TSNode function) {
    const TSNode body = py::field(function, "body");
    for (const TSNode statement : py::namedChildren(body)) {
        if (py::is(statement, "comment")) {
            continue;
        }
        if (!py::is(statement, "expression_statement")) {
            return {};
        }
        const TSNode string = ts_node_named_child(statement, 0);
        const QList<TSNode> parts = py::namedChildren(string);
        if (!py::is(string, "string") || parts.size() < 2) {
            return {};
        }
        return cleanDoc(text.mid(py::endOf(parts.first()), py::startOf(parts.last()) - py::endOf(parts.first())));
    }
    return {};
}

QString signatureOf(const QString& text, TSNode function) {
    const QString name = py::textOf(text, py::field(function, "name"));
    const bool isAsync = QStringView(text).mid(py::startOf(function)).startsWith(QLatin1String("async"));
    QString signature = (isAsync ? QStringLiteral("async def ") : QStringLiteral("def ")) + name
                        + py::textOf(text, py::field(function, "parameters")).simplified();
    const TSNode returns = py::field(function, "return_type");
    if (!py::isNull(returns)) {
        signature += QStringLiteral(" -> ") + py::textOf(text, returns).simplified();
    }
    return signature.left(kMaxSignatureChars);
}

PytestFixture readFixture(const Walk& walk, TSNode function, TSNode decorator, const Decorator& read, const QString& className) {
    const TSNode name = py::field(function, "name");
    PytestFixture fixture;
    fixture.function = py::textOf(walk.text, name);
    fixture.name = fixture.function;
    fixture.file = walk.file;
    fixture.line = lineOf(name);
    fixture.column = columnOf(name);
    fixture.className = className;
    fixture.decorator = py::textOf(walk.text, decorator).simplified().left(kMaxSignatureChars);
    fixture.signature = signatureOf(walk.text, function);
    fixture.doc = docstring(walk.text, function);
    if (!ts_node_is_null(read.call)) {
        if (const auto renamed = literal(walk.text, keywordValue(walk.text, read.call, "name")); renamed && !renamed->isEmpty()) {
            fixture.name = *renamed;
        }
        const TSNode scope = keywordValue(walk.text, read.call, "scope");
        if (!py::isNull(scope)) {
            fixture.scope = literal(walk.text, scope).value_or(py::textOf(walk.text, scope).simplified());
        }
        fixture.autouse = py::textOf(walk.text, keywordValue(walk.text, read.call, "autouse")) == QLatin1String("True");
    }
    return fixture;
}

QList<PytestParameter> parametersOf(const QString& text, TSNode function, bool method) {
    QList<PytestParameter> result;
    bool first = true;
    for (const TSNode parameter : py::namedChildren(py::field(function, "parameters"))) {
        if (py::is(parameter, "comment")) {
            continue;
        }
        const bool skip = first && method;
        first = false;
        TSNode name = parameter;
        if (py::is(parameter, "typed_parameter")) {
            name = ts_node_named_child(parameter, 0);
        }
        if (skip || !py::is(name, "identifier")) {
            continue;
        }
        result.append({py::textOf(text, name), py::startOf(name), py::endOf(name), lineOf(name), columnOf(name)});
    }
    return result;
}

PytestFunction readFunction(const Walk& walk, TSNode function, const ClassContext& owner) {
    PytestFunction result;
    const TSNode name = py::field(function, "name");
    result.name = py::textOf(walk.text, name);
    result.className = owner.name;
    result.line = lineOf(name);
    result.injectable = owner.injectable;
    result.explained = owner.explained;
    for (const TSNode decorator : decoratorsOf(function)) {
        const Decorator read = readDecorator(walk.text, decorator);
        if (isFixtureDecorator(walk.imports, read.target)) {
            const PytestFixture fixture = readFixture(walk, function, decorator, read, owner.name);
            result.fixture = true;
            result.fixtureName = fixture.name;
            if (walk.module != nullptr) {
                walk.module->fixtures.append(fixture);
            }
        } else if (!isMark(read.target) || !readMark(walk.text, read, result.explained)) {
            result.injectable = false;
        }
    }
    result.test = walk.testFile && result.name.startsWith(QLatin1String("test"))
                  && (owner.name.isEmpty() || owner.testClass);
    result.parameters = parametersOf(walk.text, function, !owner.name.isEmpty());
    return result;
}

ClassContext readClass(const Walk& walk, TSNode node, const ClassContext& outer) {
    ClassContext context;
    context.name = py::textOf(walk.text, py::field(node, "name"));
    context.testClass = context.name.startsWith(QLatin1String("Test")) && (outer.name.isEmpty() || outer.testClass);
    // 有基底類別時可能是 unittest.TestCase 或從基底繼承 fixture，不檢查
    // With base classes it may be a unittest.TestCase or inherit fixtures, so it is not checked.
    context.injectable = outer.injectable && py::namedChildren(py::field(node, "superclasses")).isEmpty();
    context.explained = outer.explained;
    for (const TSNode decorator : decoratorsOf(node)) {
        const Decorator read = readDecorator(walk.text, decorator);
        if (!isMark(read.target) || !readMark(walk.text, read, context.explained)) {
            context.injectable = false;
        }
    }
    return context;
}

bool isContainer(TSNode node) {
    for (const char* type : {"block", "if_statement", "elif_clause", "else_clause", "try_statement", "except_clause",
                             "finally_clause", "with_statement", "decorated_definition"}) {
        if (py::is(node, type)) {
            return true;
        }
    }
    return false;
}

void readImport(Imports& imports, const QString& text, TSNode statement) {
    const bool from = py::is(statement, "import_from_statement");
    const QString module = from ? compact(py::textOf(text, py::field(statement, "module_name"))) : QString();
    for (const TSNode child : py::namedChildren(statement)) {
        if (py::is(child, "wildcard_import")) {
            imports.star = true;
        }
        if (from && ts_node_eq(child, py::field(statement, "module_name"))) {
            continue;
        }
        const bool aliased = py::is(child, "aliased_import");
        const QString name = compact(py::textOf(text, aliased ? py::field(child, "name") : child));
        if (!aliased && !py::is(child, "dotted_name")) {
            continue;
        }
        const QString bound = aliased ? py::textOf(text, py::field(child, "alias")) : name.section(u'.', 0, 0);
        imports.bound.insert(bound);
        if (!from && name == QLatin1String("pytest")) {
            imports.pytestModules.insert(bound);
        } else if (from && (module == QLatin1String("pytest") || module == QLatin1String("_pytest.fixtures"))
                   && name == QLatin1String("fixture")) {
            imports.fixtureNames.insert(bound);
        }
    }
}

void collectImports(Imports& imports, const QString& text, TSNode node, int depth) {
    if (depth > kMaxDepth) {
        return;
    }
    for (const TSNode child : py::namedChildren(node)) {
        if (py::is(child, "import_statement") || py::is(child, "import_from_statement")) {
            readImport(imports, text, child);
        } else if (isContainer(child) && !py::is(child, "decorated_definition")) {
            collectImports(imports, text, child, depth + 1);
        }
    }
}

// 模組層級的 pytest_plugins、pytestmark 的 parametrize / Module-level pytest_plugins, or a parametrize in pytestmark.
bool opaqueAssignment(const QString& text, TSNode statement) {
    const TSNode assignment = ts_node_named_child(statement, 0);
    if (!py::is(assignment, "assignment")) {
        return false;
    }
    const QString target = py::textOf(text, py::field(assignment, "left"));
    return target == QLatin1String("pytest_plugins")
           || (target == QLatin1String("pytestmark")
               && py::textOf(text, py::field(assignment, "right")).contains(QLatin1String("parametrize")));
}

void visit(Walk& walk, TSNode node, const ClassContext& owner, int depth) {
    if (depth > kMaxDepth) {
        return;
    }
    for (const TSNode child : py::namedChildren(node)) {
        if (py::is(child, "function_definition")) {
            const PytestFunction function = readFunction(walk, child, owner);
            if (walk.functions != nullptr) {
                walk.functions->append(function);
            }
            if (walk.module != nullptr && owner.name.isEmpty() && function.name == QLatin1String("pytest_generate_tests")) {
                walk.module->opaque = true;
            }
        } else if (py::is(child, "class_definition")) {
            visit(walk, py::field(child, "body"), readClass(walk, child, owner), depth + 1);
        } else if (py::is(child, "expression_statement") && owner.name.isEmpty() && walk.module != nullptr) {
            walk.module->opaque = walk.module->opaque || opaqueAssignment(walk.text, child);
        } else if (py::is(child, "decorated_definition")) {
            visit(walk, child, owner, depth + 1);
        } else if (isContainer(child)) {
            visit(walk, child, owner, depth);
        }
    }
}

Imports importsOf(const QString& text, const TSTree* tree) {
    Imports imports;
    collectImports(imports, text, ts_tree_root_node(tree), 0);
    return imports;
}

// 定義節點所在的類別情境；在函式裡（巢狀函式）時為空值
// The class context of a definition; nothing inside a function (a nested function).
std::optional<ClassContext> ownerOf(const Walk& walk, TSNode definition, int depth) {
    TSNode node = ts_node_parent(definition);
    while (!py::isNull(node) && !py::is(node, "module")) {
        if (py::is(node, "function_definition") || depth > kMaxDepth) {
            return {};
        }
        if (py::is(node, "class_definition")) {
            const auto outer = ownerOf(walk, node, depth + 1);
            return outer ? std::optional(readClass(walk, node, *outer)) : std::nullopt;
        }
        node = ts_node_parent(node);
    }
    return ClassContext{};
}

bool identifierChar(QChar ch) {
    return ch.isLetterOrNumber() || ch == u'_';
}

int skipSpaceBack(const QString& text, int index) {
    while (index >= 0 && text.at(index).isSpace()) {
        --index;
    }
    return index;
}

// 往回找未配對的 '('；先遇到未配對的 [ 或 { 就放棄 / Find the unmatched '(' backwards; give up at an unmatched [ or {.
int openParenthesis(const QString& text, int from) {
    int depth = 0;
    const int stop = std::max(0, from - kMaxSlotLookback);
    for (int i = from; i >= stop; --i) {
        const QChar ch = text.at(i);
        if (ch == u')' || ch == u']' || ch == u'}') {
            ++depth;
        } else if (ch == u'(' || ch == u'[' || ch == u'{') {
            if (depth == 0) {
                return ch == u'(' ? i : -1;
            }
            --depth;
        }
    }
    return -1;
}

// '(' 前面是「def 名稱」時回傳名稱，並把 def 的位置寫進 defStart / The name when "def name" precedes the '(',
// with the position of def in defStart.
QString definedName(const QString& text, int open, int* defStart) {
    const int end = skipSpaceBack(text, open - 1);
    int start = end + 1;
    while (start > 0 && identifierChar(text.at(start - 1))) {
        --start;
    }
    const int keywordEnd = skipSpaceBack(text, start - 1);
    if (start > end || keywordEnd == start - 1 || keywordEnd < 2
        || QStringView(text).mid(keywordEnd - 2, 3) != QLatin1String("def")
        || (keywordEnd >= 3 && identifierChar(text.at(keywordEnd - 3)))) {
        return {};
    }
    *defStart = keywordEnd - 2;
    return text.mid(start, end - start + 1);
}

// 參數列裡已有的參數名稱（不含正在輸入的那一個）/ The parameter names already in the list, except the one being typed.
QStringList presentNames(const QString& text, int open, int caretStart) {
    QStringList names;
    int depth = 0;
    int pieceStart = open + 1;
    const int stop = static_cast<int>(std::min<qsizetype>(text.size(), open + kMaxSlotLookback));
    for (int i = open + 1; i <= stop; ++i) {
        const QChar ch = i < text.size() ? text.at(i) : u')';
        if ((ch == u',' || ch == u')') && depth == 0) {
            if (caretStart < pieceStart || caretStart > i) {
                const QString piece = text.mid(pieceStart, i - pieceStart).trimmed();
                qsizetype length = 0;
                while (length < piece.size() && identifierChar(piece.at(length))) {
                    ++length;
                }
                if (length > 0) {
                    names.append(piece.left(length));
                }
            }
            if (ch == u')') {
                break;
            }
            pieceStart = i + 1;
        } else if (ch == u'(' || ch == u'[' || ch == u'{') {
            ++depth;
        } else if (ch == u')' || ch == u']' || ch == u'}') {
            --depth;
        }
    }
    return names;
}

// def 上方連續的裝飾器行裡有沒有 fixture，與 name= 改的名稱 / Whether the decorator lines right above the def hold a
// fixture decorator, and its name= override.
std::optional<QString> fixtureAbove(const QString& text, int lineBegin, const QString& function) {
    QStringList lines;
    int end = lineBegin - 1;
    for (int count = 0; end > 0 && count < kMaxDecoratorLines; ++count) {
        const int begin = static_cast<int>(text.lastIndexOf(u'\n', end - 1)) + 1;
        const QString line = text.mid(begin, end - begin).trimmed();
        if (line.isEmpty() || line.endsWith(u':') || line.startsWith(QLatin1String("def "))
            || line.startsWith(QLatin1String("class "))) {
            break;
        }
        lines.prepend(line);
        end = begin - 1;
    }
    const QString joined = lines.join(u' ');
    const QRegularExpression decorator(QStringLiteral("@\\s*([\\w.]*\\.)?(fixture|yield_fixture)\\b"));
    if (!decorator.match(joined).hasMatch()) {
        return {};
    }
    const auto renamed = QRegularExpression(QStringLiteral("\\bname\\s*=\\s*[\"']([^\"']+)[\"']")).match(joined);
    return renamed.hasMatch() ? renamed.captured(1) : function;
}

// def 所在行往上第一個縮排較少的 class 名稱 / The first class with less indentation above the def line.
QString classAbove(const QString& text, int lineBegin) {
    const qsizetype indent = leadingSpaces(text.mid(lineBegin, kMaxSlotLookback));
    if (indent == 0) {
        return {};
    }
    int end = lineBegin - 1;
    for (int count = 0; end > 0 && count < kMaxSlotLookback; ++count) {
        const int begin = static_cast<int>(text.lastIndexOf(u'\n', end - 1)) + 1;
        const QString line = text.mid(begin, end - begin);
        end = begin - 1;
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(u'#') || leadingSpaces(line) >= indent) {
            continue;
        }
        if (!trimmed.startsWith(QLatin1String("class "))) {
            return {};
        }
        qsizetype length = 0;
        const QString rest = trimmed.mid(QStringLiteral("class ").size()).trimmed();
        while (length < rest.size() && identifierChar(rest.at(length))) {
            ++length;
        }
        return rest.left(length);
    }
    return {};
}

}  // namespace

bool isPytestTestFile(const QString& path) {
    const QString name = QFileInfo(path).fileName();
    return name.endsWith(QLatin1String(".py"))
           && (name.startsWith(QLatin1String("test_")) || name.endsWith(QLatin1String("_test.py")));
}

bool isPytestConftest(const QString& path) {
    return QFileInfo(path).fileName() == QLatin1String("conftest.py");
}

PytestModule readPytestModule(const TSTree* tree, const QString& text, const QString& file) {
    PytestModule module;
    if (tree == nullptr) {
        return module;
    }
    Walk walk{text, file, false, importsOf(text, tree), &module, nullptr};
    module.imported = walk.imports.bound;
    module.opaque = walk.imports.star;
    visit(walk, ts_tree_root_node(tree), {}, 0);
    return module;
}

PytestModule readPytestModule(const QString& text, const QString& file) {
    // 便宜的預先篩選：沒有 fixture 字樣也沒有匯入的檔案不必解析
    // A cheap filter: a file that never says fixture or imports anything needs no parse.
    if (text.isEmpty() || text.size() > kMaxFileChars
        || (!text.contains(QLatin1String("fixture")) && !text.contains(QLatin1String("import"))
            && !text.contains(QLatin1String("pytest_")))) {
        return {};
    }
    const PythonTree tree = parsePython(text);
    return readPytestModule(tree.get(), text, file);
}

QList<PytestFunction> pytestFunctions(const TSTree* tree, const QString& text, const QString& file) {
    QList<PytestFunction> functions;
    if (tree == nullptr) {
        return functions;
    }
    Walk walk{text, file, isPytestTestFile(file), importsOf(text, tree), nullptr, &functions};
    visit(walk, ts_tree_root_node(tree), {}, 0);
    return functions;
}

std::optional<PytestReference> pytestParameterAt(const TSTree* tree, const QString& text, int position, const QString& file) {
    if (tree == nullptr) {
        return {};
    }
    const TSNode node = py::nodeAt(tree, position);
    if (!py::is(node, "identifier")) {
        return {};
    }
    TSNode parameters = ts_node_parent(node);
    if (py::is(parameters, "typed_parameter")) {
        parameters = ts_node_parent(parameters);
    }
    const TSNode function = ts_node_parent(parameters);
    if (!py::is(parameters, "parameters") || !py::is(function, "function_definition")) {
        return {};
    }
    const Walk walk{text, file, isPytestTestFile(file), importsOf(text, tree), nullptr, nullptr};
    const auto owner = ownerOf(walk, function, 0);
    if (!owner) {
        return {};
    }
    PytestReference reference{readFunction(walk, function, *owner), {}};
    if (!reference.function.test && !reference.function.fixture) {
        return {};
    }
    for (const PytestParameter& parameter : std::as_const(reference.function.parameters)) {
        if (parameter.start == py::startOf(node)) {
            reference.parameter = parameter;
            return reference;
        }
    }
    return {};
}

std::optional<PytestFixture> pytestFixtureDefinitionAt(const TSTree* tree, const QString& text, int position,
                                                       const QString& file) {
    if (tree == nullptr) {
        return {};
    }
    const TSNode node = py::nodeAt(tree, position);
    const TSNode function = ts_node_parent(node);
    if (!py::is(node, "identifier") || !py::is(function, "function_definition")
        || !ts_node_eq(py::field(function, "name"), node)) {
        return {};
    }
    PytestModule module;
    const Walk walk{text, file, false, importsOf(text, tree), &module, nullptr};
    const auto owner = ownerOf(walk, function, 0);
    if (!owner) {
        return {};
    }
    readFunction(walk, function, *owner);
    if (module.fixtures.isEmpty()) {
        return {};
    }
    return module.fixtures.first();
}

std::optional<PytestSlot> pytestParameterSlot(const QString& text, int position, const QString& file) {
    if (position < 0 || position > text.size()) {
        return {};
    }
    int start = position;
    while (start > 0 && position - start < kMaxSlotLookback && identifierChar(text.at(start - 1))) {
        --start;
    }
    const int before = skipSpaceBack(text, start - 1);
    if ((start < position && text.at(start).isDigit()) || before < 0
        || (text.at(before) != u'(' && text.at(before) != u',')) {
        return {};
    }
    const int open = openParenthesis(text, before);
    int defStart = -1;
    const QString function = open < 0 ? QString() : definedName(text, open, &defStart);
    if (function.isEmpty()) {
        return {};
    }
    const int lineBegin = static_cast<int>(text.lastIndexOf(u'\n', std::max(0, defStart - 1))) + 1;
    PytestSlot slot;
    slot.start = start;
    slot.className = classAbove(text, lineBegin);
    const auto fixture = fixtureAbove(text, lineBegin, function);
    const bool test = isPytestTestFile(file) && function.startsWith(QLatin1String("test"))
                      && (slot.className.isEmpty() || slot.className.startsWith(QLatin1String("Test")));
    // 方法的第一個參數是 self / A method's first parameter is self.
    if ((!test && !fixture) || (!slot.className.isEmpty() && before == open)) {
        return {};
    }
    slot.ownFixture = fixture.value_or(QString());
    slot.present = presentNames(text, open, start);
    return slot;
}

}  // namespace je
