#include "syntax/EditorAnalysis.h"

#include "syntax/LanguageInjection.h"
#include "syntax/PythonNodes.h"
#include "syntax/PythonScopes.h"
#include "syntax/RuleHighlighter.h"
#include "syntax/Spelling.h"

#include <QStringTokenizer>

namespace je {

namespace {

constexpr int kMaxRuleLine = 4096;
constexpr int kMinFence = 3;

class Scanner {
public:
    Scanner(const AnalysisSnapshot& input, std::stop_token stop) : input_(input), stop_(stop), languages_(input.languages) {}

    EditorAnalysis scan() {
        if (input_.text.size() > AnalysisSnapshot::kMaxChars || stop_.stop_requested()) {
            return {};
        }
        if (input_.language == "python" && input_.tree) {
            if (input_.methodSeparators) {
                result_.separators = pythonDefinitionLines(input_.tree.get());
            }
            if (input_.spelling || input_.injections || input_.codeVision) {
                python();
            }
        } else if (input_.language == "markdown") {
            markdown();
        } else if (input_.spelling && input_.rules) {
            byRules();
        }
        return std::move(result_);
    }

private:
    void prose(int start, int end) {
        if (!input_.spelling) {
            return;
        }
        const QStringView text(input_.text);
        checkSpelling(text.sliced(start, end - start), start, input_.accepted, result_.issues);
    }

    void addFragment(EmbeddedCode code, const QList<int>& offsets = {}) {
        const auto room = EditorAnalysis::kMaxTokens - static_cast<int>(result_.tokens.size());
        for (auto token : languages_.highlight(code.language, code.text, room, stop_)) {
            token.start = code.start + (offsets.isEmpty() ? token.start : offsets[token.start]);
            token.end = code.start + (offsets.isEmpty() ? token.end : offsets[token.end]);
            result_.tokens.append(token);
        }
        result_.fragments.append(std::move(code));
    }

    bool injectString(TSNode node) {
        if (!input_.injections || result_.fragments.size() >= EditorAnalysis::kMaxFragments) {
            return false;
        }
        QList<int> offsets;
        auto fragment = pythonFragment(input_.text, node, &offsets);
        if (!fragment) {
            return false;
        }
        const bool injected = !fragment->language.isEmpty();
        addFragment(std::move(*fragment), offsets);
        return injected;
    }

    void definition(TSNode node) {
        const auto name = py::field(node, "name");
        if (py::isNull(name) || ts_node_is_missing(name)) {
            return;
        }
        const auto parent = ts_node_parent(node);
        const auto point = ts_node_start_point(py::is(parent, "decorated_definition") ? parent : node);
        result_.definitions.append({static_cast<int>(point.row), static_cast<int>(point.column / py::kBytesPerUnit),
                                    py::startOf(name)});
    }

    void python() {
        TSTreeCursor cursor = ts_tree_cursor_new(ts_tree_root_node(input_.tree.get()));
        while (!stop_.stop_requested()) {
            const TSNode node = ts_tree_cursor_current_node(&cursor);
            if (input_.codeVision && (py::is(node, "class_definition") || py::is(node, "function_definition"))) {
                definition(node);
            }
            if (py::is(node, "comment") || py::is(node, "string_content")) {
                prose(py::startOf(node), py::endOf(node));
            } else if (!(py::is(node, "string") && injectString(node)) && ts_tree_cursor_goto_first_child(&cursor)) {
                continue;
            }
            while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
                if (!ts_tree_cursor_goto_parent(&cursor)) {
                    ts_tree_cursor_delete(&cursor);
                    return;
                }
            }
        }
        ts_tree_cursor_delete(&cursor);
    }

    void markdown() {
        QStringView fence;
        QString language;
        int first = 0;
        int start = 0;
        for (const auto line : QStringTokenizer(input_.text, u'\n')) {
            if (stop_.stop_requested()) {
                return;
            }
            const auto body = line.trimmed();
            const bool indent = line.startsWith(u"    ") || line.startsWith(u'\t');
            if (!fence.isEmpty()) {
                if (!indent && body.startsWith(fence) && body.count(fence.front()) == body.size()) {
                    if (input_.injections && start - first <= EmbeddedCode::kMaxChars
                        && result_.fragments.size() < EditorAnalysis::kMaxFragments) {
                        addFragment({EmbeddedCode::Host::Fence, first, start, fence.toString(), language,
                                     input_.text.mid(first, start - first)});
                    }
                    fence = {};
                }
            } else if (!indent && (body.startsWith(u"```") || body.startsWith(u"~~~"))) {
                int length = kMinFence;
                while (length < body.size() && body[length] == body.front()) {
                    ++length;
                }
                fence = body.first(length);
                first = start + static_cast<int>(line.size()) + 1;
                language = languages_.fenceLanguage(body.sliced(length));
            } else if (!indent) {
                prose(start, start + static_cast<int>(line.size()));
            }
            start += static_cast<int>(line.size()) + 1;
        }
    }

    void byRules() {
        int start = 0;
        int state = -1;
        for (const auto line : QStringTokenizer(input_.text, u'\n')) {
            if (stop_.stop_requested() || line.size() > kMaxRuleLine || result_.issues.size() >= EditorAnalysis::kMaxIssues) {
                return;
            }
            state = input_.rules->highlightLine(line.toString(), state, [this, start](int offset, int length, TokenStyle style) {
                if (style == TokenStyle::Comment || style == TokenStyle::String) {
                    prose(start + offset, start + offset + length);
                }
            });
            start += static_cast<int>(line.size()) + 1;
        }
    }

    const AnalysisSnapshot& input_;
    std::stop_token stop_;
    EmbeddedLanguages languages_;
    EditorAnalysis result_;
};

}  // namespace

EditorAnalysis analyzeEditor(const AnalysisSnapshot& input, std::stop_token stop) {
    return Scanner(input, stop).scan();
}

}  // namespace je
