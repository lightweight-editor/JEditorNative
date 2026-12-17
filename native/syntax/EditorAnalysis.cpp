#include "syntax/EditorAnalysis.h"

#include "syntax/PythonNodes.h"
#include "syntax/RuleHighlighter.h"
#include "syntax/Spelling.h"

#include <QStringTokenizer>

namespace je {

namespace {

constexpr int kMaxRuleLine = 4096;
constexpr int kMinFence = 3;

class Scanner {
public:
    Scanner(const AnalysisSnapshot& input, std::stop_token stop) : input_(input), stop_(stop) {}

    EditorAnalysis scan() {
        if (!input_.spelling || input_.text.size() > AnalysisSnapshot::kMaxChars || stop_.stop_requested()) {
            return {};
        }
        if (input_.language == "python" && input_.tree) {
            python();
        } else if (input_.language == "markdown") {
            markdown();
        } else if (input_.rules) {
            byRules();
        }
        return std::move(result_);
    }

private:
    void prose(int start, int end) {
        const QStringView text(input_.text);
        checkSpelling(text.sliced(start, end - start), start, input_.accepted, result_.issues);
    }

    void python() {
        TSTreeCursor cursor = ts_tree_cursor_new(ts_tree_root_node(input_.tree.get()));
        while (!stop_.stop_requested()) {
            const TSNode node = ts_tree_cursor_current_node(&cursor);
            if (py::is(node, "comment") || py::is(node, "string_content")) {
                prose(py::startOf(node), py::endOf(node));
            } else if (ts_tree_cursor_goto_first_child(&cursor)) {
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
        int start = 0;
        for (const auto line : QStringTokenizer(input_.text, u'\n')) {
            if (stop_.stop_requested()) {
                return;
            }
            const auto body = line.trimmed();
            const bool indent = line.startsWith(u"    ") || line.startsWith(u'\t');
            if (!fence.isEmpty()) {
                if (!indent && body.startsWith(fence) && body.count(fence.front()) == body.size()) {
                    fence = {};
                }
            } else if (!indent && (body.startsWith(u"```") || body.startsWith(u"~~~"))) {
                int length = kMinFence;
                while (length < body.size() && body[length] == body.front()) {
                    ++length;
                }
                fence = body.first(length);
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
    EditorAnalysis result_;
};

}  // namespace

EditorAnalysis analyzeEditor(const AnalysisSnapshot& input, std::stop_token stop) {
    return Scanner(input, stop).scan();
}

}  // namespace je
