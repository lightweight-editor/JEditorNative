#include "syntax/StructuralSearch.h"

#include "syntax/SyntaxTree.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <tree_sitter/api.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace je {

// 編譯後的範本結構；放在具名命名空間，讓 StructuralSearch::Pattern 可以當成員使用
// The compiled template structure, in a named namespace so StructuralSearch::Pattern can hold it.
namespace structural {

struct PatternNode {
    std::string type;
    /// 不再往下比的節點（葉節點、字串）比對的文字 / The text compared for nodes not walked further.
    QString text;
    /// 子節點之間沒被節點涵蓋的非空白文字 / Non-blank text between the children that no child covers.
    QString gaps;
    int variable = -1;
    /// 變數佔據清單的一格時可以符合零到多個兄弟節點 / A variable filling a list slot may match several siblings.
    bool listItem = false;
    bool atomic = false;
    std::vector<PatternNode> children;
};

struct VariableRule {
    QString name;
    QString regex;
    bool invert = false;
    int minCount = 1;
    int maxCount = 1;
};

}  // namespace structural

using structural::PatternNode;
using structural::VariableRule;

struct StructuralSearch::Pattern {
    PatternNode root;
    std::vector<PatternNode> sequence;
    bool isSequence = false;
    std::vector<VariableRule> variables;
    int target = -1;
    QString replacement;
};

namespace {

// Tree-sitter 收到的是 UTF-16，位元組位置是字元位置的兩倍 / Tree-sitter reads UTF-16: bytes are twice the characters.
constexpr int kBytesPerUnit = 2;
// 每個起點最多比對的節點數，限制多個可變長度變數的回溯 / Node comparisons per starting point, bounding backtracking.
constexpr int kMaxSteps = 200000;
constexpr char16_t kGapSeparator = u'\x1f';

using TreePointer = std::unique_ptr<TSTree, decltype(&ts_tree_delete)>;

QString translated(const char* source) {
    return QCoreApplication::translate("StructuralSearch", source);
}

QString tokenFor(const QString& name) {
    return QStringLiteral("__ssr_") + name;
}

StructuralVariable exactlyOnce(const QString& name) {
    StructuralVariable variable;
    variable.name = name;
    return variable;
}

const QRegularExpression& variablePattern() {
    static const QRegularExpression pattern(QStringLiteral(R"(\$([A-Za-z_][A-Za-z0-9_]*)\$)"));
    return pattern;
}

int startOf(TSNode node) {
    return static_cast<int>(ts_node_start_byte(node)) / kBytesPerUnit;
}

int endOf(TSNode node) {
    return static_cast<int>(ts_node_end_byte(node)) / kBytesPerUnit;
}

QStringView viewOf(const QString& source, TSNode node) {
    return QStringView(source).sliced(startOf(node), endOf(node) - startOf(node));
}

bool hasType(TSNode node, const char* type) {
    return std::strcmp(ts_node_type(node), type) == 0;
}

QString withoutCarriageReturns(QStringView view) {
    QString result = view.toString();
    result.remove(u'\r');
    return result;
}

bool sameText(QStringView code, const QString& pattern) {
    return code.contains(u'\r') ? withoutCarriageReturns(code) == pattern : code == pattern;
}

// 註解與逗號不影響結構：f(a,) 與 f(a) 相同 / Comments and commas carry no structure: f(a,) equals f(a).
std::vector<TSNode> relevantChildren(TSNode node) {
    std::vector<TSNode> children;
    const uint32_t count = ts_node_child_count(node);
    children.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        const TSNode child = ts_node_child(node, i);
        if (!ts_node_is_extra(child) && !hasType(child, ",")) {
            children.push_back(child);
        }
    }
    return children;
}

// 字串內容之類由隱藏記號組成的文字不是子節點，要另外比 / Text from hidden tokens, such as string content, is no child.
QString gapsOf(TSNode node, const QString& source) {
    QString gaps;
    int at = startOf(node);
    const auto take = [&](int until) {
        const QStringView gap = QStringView(source).sliced(at, std::max(0, until - at)).trimmed();
        if (!gap.isEmpty()) {
            gaps += gap;
            gaps += QChar(kGapSeparator);
        }
    };
    const uint32_t count = ts_node_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
        const TSNode child = ts_node_child(node, i);
        take(startOf(child));
        at = std::max(at, endOf(child));
    }
    take(endOf(node));
    return gaps;
}

// (a) 與 a 視為相同 / (a) and a are the same.
TSNode stripParentheses(TSNode node) {
    while (hasType(node, "parenthesized_expression")) {
        TSNode inner = node;
        int found = 0;
        const uint32_t count = ts_node_named_child_count(node);
        for (uint32_t i = 0; i < count; ++i) {
            const TSNode child = ts_node_named_child(node, i);
            if (!ts_node_is_extra(child)) {
                inner = child;
                ++found;
            }
        }
        if (found != 1) {
            break;
        }
        node = inner;
    }
    return node;
}

TreePointer parsePython(const QString& source) {
    TSParser* parser = ts_parser_new();
    ts_parser_set_language(parser, grammarFor(QStringLiteral("python")));
    TSTree* tree = ts_parser_parse_string_encoding(parser, nullptr, reinterpret_cast<const char*>(source.utf16()),
                                                   static_cast<uint32_t>(source.size() * kBytesPerUnit),
                                                   TSInputEncodingUTF16LE);
    ts_parser_delete(parser);
    return TreePointer(tree, &ts_tree_delete);
}

QString leadingWhitespace(QStringView line) {
    qsizetype count = 0;
    while (count < line.size() && (line.at(count) == u' ' || line.at(count) == u'\t')) {
        ++count;
    }
    return line.first(count).toString();
}

QString indentAt(const QString& source, int position) {
    const qsizetype lineStart = position > 0 ? source.lastIndexOf(u'\n', position - 1) + 1 : 0;
    return leadingWhitespace(QStringView(source).sliced(lineStart, position - lineStart));
}

// 範本可能整段縮排貼上；去掉共同縮排與結尾空白再解析 / Templates may be pasted indented: drop the common indent.
QString normalizedTemplate(const QString& source) {
    QString cleaned = source;
    cleaned.remove(u'\r');
    QStringList lines = cleaned.split(u'\n');
    while (!lines.isEmpty() && lines.first().trimmed().isEmpty()) {
        lines.removeFirst();
    }
    qsizetype common = -1;
    for (const QString& line : std::as_const(lines)) {
        if (!line.trimmed().isEmpty()) {
            const qsizetype indent = leadingWhitespace(line).size();
            common = common < 0 ? indent : std::min(common, indent);
        }
    }
    for (QString& line : lines) {
        line = line.trimmed().isEmpty() ? QString() : line.mid(std::max<qsizetype>(common, 0));
    }
    QString result = lines.join(u'\n');
    while (!result.isEmpty() && result.back().isSpace()) {
        result.chop(1);
    }
    return result;
}

QString withTokens(const QString& source) {
    QString result;
    qsizetype at = 0;
    for (auto it = variablePattern().globalMatch(source); it.hasNext();) {
        const auto match = it.next();
        result += QStringView(source).sliced(at, match.capturedStart() - at);
        // 解析前把 $name$ 換成識別字 / Before parsing, $name$ becomes an identifier.
        result += tokenFor(match.captured(1));
        at = match.capturedEnd();
    }
    result += QStringView(source).sliced(at);
    return result;
}

bool hasVariable(const PatternNode& node) {
    return node.variable >= 0
           || std::any_of(node.children.cbegin(), node.children.cend(), [](const PatternNode& child) { return hasVariable(child); });
}

// 把範本的語法樹轉成不依賴 Tree-sitter 的結構，可以在任何執行緒比對
// Turns the template's tree into a structure independent of Tree-sitter, usable on any thread.
class PatternBuilder {
public:
    PatternBuilder(const QString& source, const QStringList& names) : source_(source), names_(names) {
        for (int i = 0; i < names.size(); ++i) {
            tokens_.insert(tokenFor(names.at(i)), i);
        }
        occurrences_.assign(static_cast<size_t>(names.size()), 0);
        sequenceOccurrences_.assign(static_cast<size_t>(names.size()), 0);
    }

    PatternNode build(TSNode node);
    void markListItems(std::vector<PatternNode>& children, const std::string& container);
    /// 每次出現都在序列位置的變數預設 0 到無限次 / Variables always in sequence slots default to 0..unlimited.
    bool sequenceLike(int variable) const {
        return occurrences_.at(variable) > 0 && occurrences_.at(variable) == sequenceOccurrences_.at(variable);
    }

private:
    const QString& source_;
    const QStringList& names_;
    QHash<QString, int> tokens_;
    std::vector<int> occurrences_;
    std::vector<int> sequenceOccurrences_;
};

PatternNode PatternBuilder::build(TSNode node) {
    node = stripParentheses(node);
    PatternNode pattern;
    pattern.type = ts_node_type(node);
    const QStringView view = viewOf(source_, node);
    const std::vector<TSNode> children = relevantChildren(node);
    if (children.empty() || pattern.type == "string_content") {
        pattern.atomic = true;
        pattern.text = withoutCarriageReturns(view);
        pattern.variable = ts_node_is_named(node) ? tokens_.value(pattern.text, -1) : -1;
        if (pattern.variable >= 0) {
            ++occurrences_[pattern.variable];
        }
        return pattern;
    }
    for (const TSNode child : children) {
        pattern.children.push_back(build(child));
    }
    // 只包著一個變數的節點（例如區塊裡的 $body$ 敘述）就是那個變數
    // A node wrapping only a variable (such as a $body$ statement in a block) is that variable.
    if (pattern.children.size() == 1 && pattern.children.front().variable >= 0 && viewOf(source_, children.front()) == view) {
        PatternNode inner = std::move(pattern.children.front());
        return inner;
    }
    markListItems(pattern.children, pattern.type);
    if (pattern.type == "string" && !hasVariable(pattern)) {
        pattern.atomic = true;
        pattern.text = withoutCarriageReturns(view);
        pattern.children.clear();
        return pattern;
    }
    pattern.gaps = gapsOf(node, source_);
    return pattern;
}

void PatternBuilder::markListItems(std::vector<PatternNode>& children, const std::string& container) {
    static const std::vector<std::string> statementLists{"block", "module", "parameters", "lambda_parameters"};
    static const std::vector<std::string> elementLists{"argument_list", "list", "tuple", "set", "expression_list",
                                                       "pattern_list"};
    const bool statements = std::find(statementLists.cbegin(), statementLists.cend(), container) != statementLists.cend();
    if (!statements && std::find(elementLists.cbegin(), elementLists.cend(), container) == elementLists.cend()) {
        return;
    }
    for (PatternNode& child : children) {
        if (child.variable < 0) {
            continue;
        }
        child.listItem = true;
        // 引數與元素只有複數名稱（args、items）才預設可變長度 / Arguments and elements are variadic by default only
        // with a plural name (args, items).
        if (statements || names_.at(child.variable).endsWith(u's')) {
            ++sequenceOccurrences_[child.variable];
        }
    }
}

struct BuiltPattern {
    std::shared_ptr<StructuralSearch::Pattern> pattern;
    QList<StructuralVariable> defaults;
};

void setRoot(StructuralSearch::Pattern& pattern, std::vector<PatternNode> statements) {
    if (statements.size() != 1) {
        pattern.isSequence = true;
        pattern.sequence = std::move(statements);
        return;
    }
    PatternNode root = std::move(statements.front());
    if (root.type == "expression_statement" && root.children.size() == 1) {
        PatternNode inner = std::move(root.children.front());
        root = std::move(inner);
    }
    root.listItem = false;
    pattern.root = std::move(root);
}

std::optional<BuiltPattern> buildPattern(const QString& search, QString* error) {
    const QString source = withTokens(normalizedTemplate(search));
    const QStringList names = structuralVariableNames(search);
    const TreePointer tree = parsePython(source);
    if (!tree) {
        *error = translated("The search template is not valid Python.");
        return std::nullopt;
    }
    const TSNode root = ts_tree_root_node(tree.get());
    const std::vector<TSNode> children = relevantChildren(root);
    if (children.empty()) {
        *error = translated("Enter a search template.");
        return std::nullopt;
    }
    if (ts_node_has_error(root)) {
        *error = translated("The search template is not valid Python.");
        return std::nullopt;
    }
    PatternBuilder builder(source, names);
    std::vector<PatternNode> statements;
    for (const TSNode child : children) {
        statements.push_back(builder.build(child));
    }
    if (statements.size() > 1) {
        builder.markListItems(statements, "module");
    }
    BuiltPattern built{std::make_shared<StructuralSearch::Pattern>(), {}};
    setRoot(*built.pattern, std::move(statements));
    for (int i = 0; i < names.size(); ++i) {
        StructuralVariable variable = exactlyOnce(names.at(i));
        if (builder.sequenceLike(i)) {
            variable.minCount = 0;
            variable.maxCount = StructuralVariable::kUnlimited;
        }
        built.defaults.append(variable);
    }
    return built;
}

bool applyRules(StructuralSearch::Pattern& pattern, const QList<StructuralVariable>& defaults,
                const StructuralTemplate& spec, QString* error) {
    for (const StructuralVariable& fallback : defaults) {
        const auto given = std::find_if(spec.variables.cbegin(), spec.variables.cend(),
                                        [&](const StructuralVariable& variable) { return variable.name == fallback.name; });
        const StructuralVariable& variable = given != spec.variables.cend() ? *given : fallback;
        if (!variable.regex.isEmpty() && !QRegularExpression(variable.regex).isValid()) {
            *error = translated("The text constraint of $%1$ is not a valid regular expression.").arg(variable.name);
            return false;
        }
        const bool unlimited = variable.maxCount == StructuralVariable::kUnlimited;
        if (variable.minCount < 0 || (!unlimited && variable.maxCount < variable.minCount)) {
            *error = translated("The count of $%1$ has a maximum below its minimum.").arg(variable.name);
            return false;
        }
        pattern.variables.push_back({variable.name, variable.regex, variable.invert, variable.minCount, variable.maxCount});
    }
    return true;
}

bool applyTargetAndReplacement(StructuralSearch::Pattern& pattern, const StructuralTemplate& spec, QString* error) {
    const auto indexOf = [&pattern](const QString& name) {
        const auto found = std::find_if(pattern.variables.cbegin(), pattern.variables.cend(),
                                        [&](const VariableRule& rule) { return rule.name == name; });
        return found == pattern.variables.cend() ? -1 : static_cast<int>(found - pattern.variables.cbegin());
    };
    if (!spec.target.isEmpty()) {
        pattern.target = indexOf(spec.target);
        if (pattern.target < 0) {
            *error = translated("The target $%1$ is not a variable of the search template.").arg(spec.target);
            return false;
        }
    }
    pattern.replacement = normalizedTemplate(spec.replacement);
    for (const QString& name : structuralVariableNames(pattern.replacement)) {
        if (indexOf(name) < 0) {
            *error = translated("The replacement uses $%1$, which the search template does not define.").arg(name);
            return false;
        }
    }
    return true;
}

// 比對一個起點：變數綁定可以回溯，同名變數必須符合相同文字
// Matches from one starting point: bindings backtrack, and a repeated variable must match identical text.
class Matcher {
public:
    Matcher(const StructuralSearch::Pattern& pattern, const QString& source) : pattern_(pattern), source_(source) {
        for (const VariableRule& rule : pattern.variables) {
            std::optional<QRegularExpression> regex;
            if (!rule.regex.isEmpty()) {
                regex.emplace(QRegularExpression::anchoredPattern(rule.regex), QRegularExpression::DotMatchesEverythingOption);
            }
            regexes_.push_back(std::move(regex));
        }
    }

    void reset() {
        bound_.clear();
        steps_ = 0;
    }
    bool matchNode(const PatternNode& pattern, TSNode code);
    /// consumed 為空時必須用完所有節點，否則回報用到哪裡 / Without consumed every node must be used.
    bool matchSequence(const std::vector<PatternNode>& patterns, int pi, const std::vector<TSNode>& codes, int ci,
                       int* consumed);
    QList<StructuralBinding> bindings() const;

private:
    struct Bound {
        int variable = -1;
        int start = -1;
        int end = -1;
    };

    bool matchList(const std::vector<PatternNode>& patterns, int pi, const std::vector<TSNode>& codes, int ci,
                   int* consumed);
    bool passes(int variable, TSNode node) const;
    bool bind(int variable, int start, int end);
    QStringView textOf(int start, int end) const {
        return start < 0 ? QStringView() : QStringView(source_).sliced(start, end - start);
    }

    const StructuralSearch::Pattern& pattern_;
    const QString& source_;
    std::vector<std::optional<QRegularExpression>> regexes_;
    std::vector<Bound> bound_;
    int steps_ = 0;
};

bool Matcher::matchNode(const PatternNode& pattern, TSNode code) {
    if (++steps_ > kMaxSteps) {
        return false;
    }
    if (pattern.variable >= 0) {
        return passes(pattern.variable, code) && bind(pattern.variable, startOf(code), endOf(code));
    }
    code = stripParentheses(code);
    if (pattern.type != ts_node_type(code)) {
        return false;
    }
    if (pattern.atomic) {
        return sameText(viewOf(source_, code), pattern.text);
    }
    if (gapsOf(code, source_) != pattern.gaps) {
        return false;
    }
    return matchSequence(pattern.children, 0, relevantChildren(code), 0, nullptr);
}

bool Matcher::matchSequence(const std::vector<PatternNode>& patterns, int pi, const std::vector<TSNode>& codes, int ci,
                            int* consumed) {
    if (pi == static_cast<int>(patterns.size())) {
        if (consumed != nullptr) {
            *consumed = ci;
            return true;
        }
        return ci == static_cast<int>(codes.size());
    }
    const PatternNode& pattern = patterns.at(pi);
    if (pattern.listItem) {
        return matchList(patterns, pi, codes, ci, consumed);
    }
    if (ci >= static_cast<int>(codes.size())) {
        return false;
    }
    const size_t mark = bound_.size();
    if (matchNode(pattern, codes.at(ci)) && matchSequence(patterns, pi + 1, codes, ci + 1, consumed)) {
        return true;
    }
    bound_.resize(mark);
    return false;
}

// 清單變數先試最多的節點，再逐一減少 / A list variable tries the most siblings first, then fewer.
bool Matcher::matchList(const std::vector<PatternNode>& patterns, int pi, const std::vector<TSNode>& codes, int ci,
                        int* consumed) {
    const int variable = patterns.at(pi).variable;
    const VariableRule& rule = pattern_.variables.at(variable);
    const int count = static_cast<int>(codes.size());
    const int limit = rule.maxCount == StructuralVariable::kUnlimited ? count : std::min(count, ci + rule.maxCount);
    int upper = ci;
    // 清單變數只收具名節點，括號之類的記號留給範本的其他部分 / Only named nodes; brackets stay with the template.
    while (upper < limit && ts_node_is_named(codes.at(upper)) && passes(variable, codes.at(upper))) {
        ++upper;
    }
    for (int end = upper; end >= ci + rule.minCount; --end) {
        if (++steps_ > kMaxSteps) {
            return false;
        }
        const size_t mark = bound_.size();
        const int start = end > ci ? startOf(codes.at(ci)) : -1;
        const int stop = end > ci ? endOf(codes.at(end - 1)) : -1;
        if (bind(variable, start, stop) && matchSequence(patterns, pi + 1, codes, end, consumed)) {
            return true;
        }
        bound_.resize(mark);
    }
    return false;
}

bool Matcher::passes(int variable, TSNode node) const {
    const auto& regex = regexes_.at(variable);
    if (!regex) {
        return true;
    }
    return regex->matchView(viewOf(source_, node)).hasMatch() != pattern_.variables.at(variable).invert;
}

bool Matcher::bind(int variable, int start, int end) {
    for (const Bound& bound : bound_) {
        if (bound.variable == variable) {
            return textOf(bound.start, bound.end) == textOf(start, end);
        }
    }
    bound_.push_back({variable, start, end});
    return true;
}

QList<StructuralBinding> Matcher::bindings() const {
    QList<StructuralBinding> result;
    result.reserve(static_cast<qsizetype>(bound_.size()));
    for (const Bound& bound : bound_) {
        result.append({pattern_.variables.at(bound.variable).name, bound.start, bound.end});
    }
    return result;
}

// 依文件順序走訪語法樹，在每個候選節點（或敘述清單的每個位置）試著比對
// Walks the tree in document order, trying each candidate node (or each position of a statement list).
class Finder {
public:
    Finder(const StructuralSearch::Pattern& pattern, const QString& source, const StructuralScope& scope)
        : pattern_(pattern), matcher_(pattern, source), scope_(scope),
          scopeEnd_(scope.end < 0 ? static_cast<int>(source.size()) : scope.end) {}

    QList<StructuralMatch> run(TSNode root);

private:
    bool stopped() const {
        return matches_.size() >= scope_.maxMatches || (scope_.cancel != nullptr && scope_.cancel->load());
    }
    bool visit(TSNode node);
    bool isCandidate(TSNode node) const;
    void trySequences(TSNode node);
    void record(int start, int end);

    const StructuralSearch::Pattern& pattern_;
    Matcher matcher_;
    const StructuralScope& scope_;
    int scopeEnd_;
    int covered_ = -1;
    QList<StructuralMatch> matches_;
};

QList<StructuralMatch> Finder::run(TSNode root) {
    TSTreeCursor cursor = ts_tree_cursor_new(root);
    bool done = false;
    while (!done && !stopped()) {
        if (visit(ts_tree_cursor_current_node(&cursor)) && ts_tree_cursor_goto_first_child(&cursor)) {
            continue;
        }
        while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
            if (!ts_tree_cursor_goto_parent(&cursor)) {
                done = true;
                break;
            }
        }
    }
    ts_tree_cursor_delete(&cursor);
    return matches_;
}

bool Finder::visit(TSNode node) {
    const int start = startOf(node);
    const int end = endOf(node);
    if (end <= scope_.start || start >= scopeEnd_ || (!scope_.nested && start < covered_)) {
        return false;
    }
    if (pattern_.isSequence) {
        if (hasType(node, "block") || hasType(node, "module")) {
            trySequences(node);
        }
        return true;
    }
    if (start >= scope_.start && end <= scopeEnd_ && isCandidate(node)) {
        matcher_.reset();
        if (matcher_.matchNode(pattern_.root, node)) {
            record(start, end);
            return scope_.nested;
        }
    }
    return true;
}

bool Finder::isCandidate(TSNode node) const {
    if (pattern_.root.variable >= 0) {
        return ts_node_is_named(node) && !ts_node_is_extra(node) && !hasType(node, "module");
    }
    return pattern_.root.type == ts_node_type(node);
}

void Finder::trySequences(TSNode node) {
    const std::vector<TSNode> children = relevantChildren(node);
    const int count = static_cast<int>(children.size());
    for (int ci = 0; ci < count && !stopped(); ++ci) {
        const int start = startOf(children.at(ci));
        if (start < scope_.start || (!scope_.nested && start < covered_)) {
            continue;
        }
        matcher_.reset();
        int consumed = ci;
        if (!matcher_.matchSequence(pattern_.sequence, 0, children, ci, &consumed) || consumed <= ci) {
            continue;
        }
        const int end = endOf(children.at(consumed - 1));
        if (end <= scopeEnd_) {
            record(start, end);
        }
    }
}

void Finder::record(int start, int end) {
    StructuralMatch match{start, end, matcher_.bindings()};
    if (pattern_.target >= 0) {
        const QString& name = pattern_.variables.at(pattern_.target).name;
        const auto found = std::find_if(match.bindings.cbegin(), match.bindings.cend(),
                                        [&](const StructuralBinding& binding) { return binding.name == name; });
        if (found == match.bindings.cend() || found->start < 0) {
            return;
        }
        match.start = found->start;
        match.end = found->end;
    }
    covered_ = std::max(covered_, end);
    if (!matches_.isEmpty() && matches_.last().start == match.start && matches_.last().end == match.end) {
        return;
    }
    matches_.append(match);
}

// 多行的變數內容：後面幾行從原本的縮排換成插入處的縮排
// A multi-line value: the following lines move from their original indentation to the insertion's.
QString reindented(const QString& value, const QString& from, const QString& to) {
    QStringList lines = value.split(u'\n');
    for (qsizetype i = 1; i < lines.size(); ++i) {
        if (lines.at(i).startsWith(from)) {
            lines[i] = to + lines.at(i).mid(from.size());
        }
    }
    return lines.join(u'\n');
}

QString bindingValue(const QString& source, const StructuralMatch& match, const QString& name, const QString& indent) {
    for (const StructuralBinding& binding : match.bindings) {
        if (binding.name != name) {
            continue;
        }
        if (binding.start < 0) {
            return {};
        }
        const QString value = withoutCarriageReturns(QStringView(source).sliced(binding.start, binding.end - binding.start));
        return value.contains(u'\n') ? reindented(value, indentAt(source, binding.start), indent) : value;
    }
    return {};
}

}  // namespace

std::optional<StructuralSearch> StructuralSearch::compile(const StructuralTemplate& spec, QString* error) {
    QString ignored;
    QString* message = error != nullptr ? error : &ignored;
    auto built = buildPattern(spec.search, message);
    if (!built || !applyRules(*built->pattern, built->defaults, spec, message)
        || !applyTargetAndReplacement(*built->pattern, spec, message)) {
        return std::nullopt;
    }
    return StructuralSearch(std::move(built->pattern));
}

QList<StructuralMatch> StructuralSearch::findMatches(const QString& source, const StructuralScope& scope) const {
    if (source.size() > SyntaxTree::kMaxParsedLength || scope.maxMatches <= 0) {
        return {};
    }
    const TreePointer tree = parsePython(source);
    if (!tree) {
        return {};
    }
    Finder finder(*pattern_, source, scope);
    return finder.run(ts_tree_root_node(tree.get()));
}

QString StructuralSearch::replacementFor(const QString& source, const StructuralMatch& match) const {
    const QString base = indentAt(source, match.start);
    QStringList output;
    const QStringList lines = pattern_->replacement.split(u'\n');
    for (const QString& line : lines) {
        const QString indent = base + leadingWhitespace(line);
        QString built;
        qsizetype at = 0;
        for (auto it = variablePattern().globalMatch(line); it.hasNext();) {
            const auto found = it.next();
            built += QStringView(line).sliced(at, found.capturedStart() - at);
            built += bindingValue(source, match, found.captured(1), indent);
            at = found.capturedEnd();
        }
        built += QStringView(line).sliced(at);
        // 只有空變數的一行（例如沒有敘述的 $body$）整行拿掉 / A line of empty variables only disappears entirely.
        if (built.trimmed().isEmpty() && !line.trimmed().isEmpty()) {
            continue;
        }
        output.append(output.isEmpty() || built.isEmpty() ? built : base + built);
    }
    return output.join(u'\n');
}

QStringList structuralVariableNames(const QString& templateText) {
    QStringList names;
    for (auto it = variablePattern().globalMatch(templateText); it.hasNext();) {
        const QString name = it.next().captured(1);
        if (!names.contains(name)) {
            names.append(name);
        }
    }
    return names;
}

QList<StructuralVariable> defaultStructuralVariables(const QString& search) {
    QString error;
    if (const auto built = buildPattern(search, &error)) {
        return built->defaults;
    }
    QList<StructuralVariable> variables;
    for (const QString& name : structuralVariableNames(search)) {
        variables.append(exactlyOnce(name));
    }
    return variables;
}

QList<StructuralTemplate> builtinStructuralTemplates() {
    const StructuralVariable anyStatements{QStringLiteral("body"), {}, false, 0, StructuralVariable::kUnlimited};
    const auto statements = [&anyStatements](const QString& name) {
        StructuralVariable variable = anyStatements;
        variable.name = name;
        return variable;
    };
    return {
        {translated("Comparison with None (==)"), QStringLiteral("$a$ == None"), QStringLiteral("$a$ is None"), {}, {}},
        {translated("Comparison with None (!=)"), QStringLiteral("$a$ != None"), QStringLiteral("$a$ is not None"), {}, {}},
        {translated("print() calls"), QStringLiteral("print($args$)"), {},
         {statements(QStringLiteral("args"))}, {}},
        {translated("Bare except"), QStringLiteral("try:\n    $body$\nexcept:\n    $handler$"),
         QStringLiteral("try:\n    $body$\nexcept Exception:\n    $handler$"),
         {statements(QStringLiteral("body")), statements(QStringLiteral("handler"))}, {}},
        {translated("len(x) == 0"), QStringLiteral("len($x$) == 0"), QStringLiteral("not $x$"), {}, {}},
        {translated("String concatenation in a loop"),
         QStringLiteral("for $item$ in $items$:\n    $before$\n    $text$ += $part$\n    $after$"), {},
         {statements(QStringLiteral("before")), statements(QStringLiteral("after"))}, {}},
        {translated("Loops over range(len(...))"), QStringLiteral("for $i$ in range(len($sequence$)):\n    $body$"), {},
         {statements(QStringLiteral("body"))}, {}},
    };
}

QByteArray saveStructuralTemplates(const QList<StructuralTemplate>& templates) {
    QJsonArray array;
    for (const StructuralTemplate& entry : templates) {
        QJsonArray variables;
        for (const StructuralVariable& variable : entry.variables) {
            variables.append(QJsonObject{{QStringLiteral("name"), variable.name},
                                         {QStringLiteral("regex"), variable.regex},
                                         {QStringLiteral("invert"), variable.invert},
                                         {QStringLiteral("min"), variable.minCount},
                                         {QStringLiteral("max"), variable.maxCount}});
        }
        array.append(QJsonObject{{QStringLiteral("name"), entry.name},
                                 {QStringLiteral("search"), entry.search},
                                 {QStringLiteral("replacement"), entry.replacement},
                                 {QStringLiteral("target"), entry.target},
                                 {QStringLiteral("variables"), variables}});
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

QList<StructuralTemplate> loadStructuralTemplates(const QByteArray& json) {
    QList<StructuralTemplate> templates;
    for (const QJsonValue& value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject object = value.toObject();
        StructuralTemplate entry{object.value(QStringLiteral("name")).toString(), object.value(QStringLiteral("search")).toString(),
                                 object.value(QStringLiteral("replacement")).toString(), {},
                                 object.value(QStringLiteral("target")).toString()};
        if (entry.search.isEmpty()) {
            continue;
        }
        for (const QJsonValue& item : object.value(QStringLiteral("variables")).toArray()) {
            const QJsonObject variable = item.toObject();
            entry.variables.append({variable.value(QStringLiteral("name")).toString(),
                                    variable.value(QStringLiteral("regex")).toString(),
                                    variable.value(QStringLiteral("invert")).toBool(),
                                    variable.value(QStringLiteral("min")).toInt(1),
                                    variable.value(QStringLiteral("max")).toInt(1)});
        }
        templates.append(entry);
    }
    return templates;
}

}  // namespace je
