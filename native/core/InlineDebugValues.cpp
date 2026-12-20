#include "core/InlineDebugValues.h"

#include <algorithm>
#include <utility>

namespace je::inline_debug {

namespace {

constexpr int kTabWidth = 8;
constexpr qsizetype kTripleQuote = 3;
constexpr QChar kEllipsis = u'\u2026';
constexpr QChar kNoQuote = u'\0';

// 跨行的掃描狀態：三引號字串、括號與反斜線都讓下一行接續同一個敘述。
// Scanner state carried across lines: triple-quoted strings, brackets and backslashes continue the
// statement on the next line.
struct ScanState {
    QChar quote = kNoQuote;
    int depth = 0;
    bool continued = false;
    // 目前的敘述是 def 或 class 的開頭：括號裡的 name= 是參數，不是關鍵字參數
    // The statement is a def or class header: name= in its brackets is a parameter, not a keyword argument.
    bool header = false;
};

struct LineScan {
    QStringList names;
    // 只有敘述的第一行才有縮排；空白行、註解行與接續行是 -1
    // Only a statement's first line has an indent; blank, comment and continuation lines are -1.
    int indent = -1;
    bool scopeHeader = false;
};

bool isKeyword(const QString& word) {
    static const QSet<QString> keywords{
        "False", "None",   "True",  "and",   "as",       "assert", "async",  "await", "break",
        "class", "continue", "def", "del",   "elif",     "else",   "except", "finally", "for",
        "from",  "global", "if",    "import", "in",      "is",     "lambda", "nonlocal", "not",
        "or",    "pass",   "raise", "return", "try",     "while",  "with",   "yield"};
    return keywords.contains(word);
}

bool isStringPrefix(const QString& word) {
    static const QSet<QString> prefixes{"r", "u", "b", "f", "t", "br", "rb", "fr", "rf", "tr", "rt"};
    return word.size() <= 2 && prefixes.contains(word.toLower());
}

bool isQuote(QChar ch) {
    return ch == u'\'' || ch == u'"';
}

bool isWordChar(QChar ch) {
    return ch.isLetterOrNumber() || ch == u'_';
}

// 一行的掃描：只取字串與註解以外的識別字 / Scans one line, taking identifiers outside strings and comments.
class LineScanner {
public:
    LineScanner(const QString& line, ScanState& state) : line_(line), state_(state) {}

    LineScan scan() {
        const bool statementStart = state_.quote == kNoQuote && state_.depth == 0 && !state_.continued;
        state_.continued = false;
        if (statementStart) {
            startStatement();
        }
        while (pos_ < line_.size()) {
            const QChar ch = line_.at(pos_);
            if (state_.quote != kNoQuote) {
                skipTripleString();
            } else if (ch == u'#') {
                break;
            } else if (isQuote(ch)) {
                openString(ch);
            } else if (ch.isLetter() || ch == u'_') {
                readWord();
            } else if (ch.isDigit()) {
                readNumber();
            } else {
                readPunctuation(ch);
            }
        }
        return result_;
    }

private:
    void startStatement() {
        int column = 0;
        while (pos_ < line_.size() && (line_.at(pos_) == u' ' || line_.at(pos_) == u'\t')) {
            column = line_.at(pos_) == u'\t' ? (column / kTabWidth + 1) * kTabWidth : column + 1;
            ++pos_;
        }
        const bool blank = pos_ >= line_.size() || line_.at(pos_) == u'#';
        result_.indent = blank ? -1 : column;
        state_.header = false;
        firstWord_ = !blank;
    }

    bool tripleAt(qsizetype at, QChar quote) const {
        return at + kTripleQuote <= line_.size() && line_.at(at) == quote && line_.at(at + 1) == quote &&
            line_.at(at + 2) == quote;
    }

    void skipTripleString() {
        while (pos_ < line_.size()) {
            if (line_.at(pos_) == u'\\') {
                pos_ += 2;
            } else if (tripleAt(pos_, state_.quote)) {
                pos_ += kTripleQuote;
                state_.quote = kNoQuote;
                return;
            } else {
                ++pos_;
            }
        }
    }

    void openString(QChar quote) {
        if (tripleAt(pos_, quote)) {
            state_.quote = quote;
            pos_ += kTripleQuote;
            return;
        }
        ++pos_;
        while (pos_ < line_.size()) {
            const QChar ch = line_.at(pos_);
            pos_ += ch == u'\\' ? 2 : 1;
            if (ch == quote) {
                return;
            }
        }
    }

    void readWord() {
        const qsizetype start = pos_;
        while (pos_ < line_.size() && isWordChar(line_.at(pos_))) {
            ++pos_;
        }
        const QString word = line_.mid(start, pos_ - start);
        // f"..."、b'...' 這類前綴屬於字串，下一輪就讀字串 / A prefix such as f"..." belongs to the string read next.
        if (pos_ < line_.size() && isQuote(line_.at(pos_)) && isStringPrefix(word)) {
            return;
        }
        if (firstWord_) {
            firstWord_ = word == "async";
            if (word == "def" || word == "class") {
                state_.header = true;
                result_.scopeHeader = true;
            }
        }
        const QString previous = std::exchange(lastWord_, word);
        if (isKeyword(word) || previous == "def" || previous == "class" || previousChar(start) == u'.' ||
            isKeywordArgument() || result_.names.contains(word)) {
            return;
        }
        result_.names.append(word);
    }

    void readNumber() {
        while (pos_ < line_.size() && (isWordChar(line_.at(pos_)) || line_.at(pos_) == u'.')) {
            ++pos_;
        }
    }

    void readPunctuation(QChar ch) {
        if (ch == u'(' || ch == u'[' || ch == u'{') {
            ++state_.depth;
        } else if (ch == u')' || ch == u']' || ch == u'}') {
            state_.depth = std::max(0, state_.depth - 1);
        } else if (ch == u'\\' && pos_ == line_.size() - 1) {
            state_.continued = true;
        }
        ++pos_;
    }

    QChar previousChar(qsizetype before) const {
        for (qsizetype i = before - 1; i >= 0; --i) {
            if (!line_.at(i).isSpace()) {
                return line_.at(i);
            }
        }
        return kNoQuote;
    }

    // 呼叫裡的 name=value：name 是參數名稱，不是變數 / name=value in a call: name is a parameter, not a variable.
    bool isKeywordArgument() const {
        if (state_.depth == 0 || state_.header) {
            return false;
        }
        qsizetype at = pos_;
        while (at < line_.size() && line_.at(at).isSpace()) {
            ++at;
        }
        return at < line_.size() && line_.at(at) == u'=' && (at + 1 >= line_.size() || line_.at(at + 1) != u'=');
    }

    const QString& line_;
    ScanState& state_;
    LineScan result_;
    qsizetype pos_ = 0;
    QString lastWord_;
    bool firstWord_ = false;
};

// 停下那行所在敘述往上找第一個縮排較小的 def／class；找不到就是模組（從第一行開始）。
// From the stopped statement, look up for the first def or class with a smaller indent; without one
// the scope is the module, starting at the first line.
qsizetype scopeStart(const QList<LineScan>& scans) {
    qsizetype statement = scans.size() - 1;
    while (statement > 0 && scans[statement].indent < 0) {
        --statement;
    }
    int level = scans[statement].indent;
    for (qsizetype i = statement - 1; i >= 0 && level > 0; --i) {
        const LineScan& scan = scans[i];
        if (scan.indent < 0 || scan.indent >= level) {
            continue;
        }
        if (scan.scopeHeader) {
            return i;
        }
        level = scan.indent;
    }
    return 0;
}

// 內層 def／class 的開頭與內容屬於別的範圍，略過 / Nested def and class headers and bodies belong to other scopes.
QMap<int, QStringList> collectNames(const QList<LineScan>& scans, qsizetype start, int firstLine) {
    QMap<int, QStringList> result;
    int skipIndent = -1;
    for (qsizetype i = start; i < scans.size(); ++i) {
        const LineScan& scan = scans[i];
        if (skipIndent >= 0) {
            if (scan.indent < 0 || scan.indent > skipIndent) {
                continue;
            }
            skipIndent = -1;
        }
        if (i != start && scan.scopeHeader) {
            skipIndent = scan.indent;
            continue;
        }
        if (!scan.names.isEmpty()) {
            result.insert(firstLine + static_cast<int>(i), scan.names);
        }
    }
    return result;
}

}  // namespace

QMap<int, QStringList> namesByLine(const QStringList& lines, int firstLine) {
    if (lines.isEmpty()) {
        return {};
    }
    QList<LineScan> scans;
    scans.reserve(lines.size());
    ScanState state;
    for (const QString& line : lines) {
        scans.append(LineScanner(line, state).scan());
    }
    return collectNames(scans, scopeStart(scans), firstLine);
}

QString clipValue(const QString& value, int limit) {
    const qsizetype keep = std::max(0, limit - 1);
    const bool clipped = value.size() > limit;
    QString text = clipped ? value.left(keep) : value;
    // 截斷不可以切開代理對 / The cut must not split a surrogate pair.
    if (clipped && !text.isEmpty() && text.back().isHighSurrogate()) {
        text.chop(1);
    }
    text.replace(u'\r', u' ');
    text.replace(u'\n', u' ');
    if (clipped) {
        text.append(kEllipsis);
    }
    return text;
}

QMap<int, QList<InlineValue>> inlineValues(const QMap<int, QStringList>& names, const QHash<QString, QString>& values,
                                           const QSet<QString>& changed) {
    QMap<int, QList<InlineValue>> result;
    for (auto line = names.cbegin(); line != names.cend(); ++line) {
        QList<InlineValue> entries;
        for (const QString& name : line.value()) {
            const auto value = values.constFind(name);
            if (value != values.cend()) {
                entries.append({name, clipValue(value.value()), changed.contains(name)});
            }
        }
        if (!entries.isEmpty()) {
            result.insert(line.key(), entries);
        }
    }
    return result;
}

QString inlineText(const QList<InlineValue>& values) {
    QStringList parts;
    parts.reserve(values.size());
    for (const InlineValue& value : values) {
        parts.append(value.name + QStringLiteral(": ") + value.value);
    }
    return parts.join(QStringLiteral(", "));
}

void InlineValueHistory::advance() {
    // 沒看到任何框架的停留（例如沒有區域變數）保留原本的基準 / A stop that recorded no frame keeps the old baseline.
    if (!current_.isEmpty()) {
        previous_ = std::exchange(current_, {});
    }
}

QSet<QString> InlineValueHistory::record(const QString& frameKey, const QHash<QString, QString>& values) {
    QSet<QString> changed;
    const auto previous = previous_.constFind(frameKey);
    if (previous != previous_.cend()) {
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            const auto old = previous->constFind(it.key());
            if (old == previous->cend() || old.value() != it.value()) {
                changed.insert(it.key());
            }
        }
    }
    current_.insert(frameKey, values);
    return changed;
}

void InlineValueHistory::clear() {
    previous_.clear();
    current_.clear();
}

}  // namespace je::inline_debug
