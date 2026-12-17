#include "core/Snippets.h"

#include "core/TextIndent.h"

#include <QMap>
#include <utility>

namespace je {
namespace {

// 讀 $n 或 ${n:預設}；回傳結束位置與預設文字，不是欄位時回傳 -1
// Read $n or ${n:default}; returns the end position and the default, or -1 when it is not a field.
qsizetype readField(const QString& body, qsizetype at, int* index, QString* placeholder) {
    qsizetype i = at + 1;
    const bool braced = i < body.size() && body[i] == u'{';
    if (braced) {
        ++i;
    }
    const qsizetype digitsStart = i;
    while (i < body.size() && body[i].isDigit()) {
        ++i;
    }
    if (i == digitsStart) {
        return -1;
    }
    bool valid = false;
    *index = body.mid(digitsStart, i - digitsStart).toInt(&valid);
    if (!valid) {
        return -1;
    }
    placeholder->clear();
    if (!braced) {
        return i;
    }
    if (i < body.size() && body[i] == u':') {
        const qsizetype close = body.indexOf(u'}', i);
        if (close < 0) {
            return -1;
        }
        *placeholder = body.mid(i + 1, close - i - 1);
        return close + 1;
    }
    return i < body.size() && body[i] == u'}' ? i + 1 : -1;
}

enum class Token { Literal, Selection, Indent, End };
struct Marker {
    QStringView name;
    Token token;
};

Marker markerAt(QStringView text) {
    static constexpr Marker marks[] = {{u"$SELECTION$", Token::Selection}, {u"${TM_SELECTED_TEXT}", Token::Selection},
                                       {u"$TM_SELECTED_TEXT", Token::Selection}, {u"$END$", Token::End},
                                       {u"$INDENT$", Token::Indent}};
    for (const auto marker : marks) {
        if (text.startsWith(marker.name)) {
            return marker;
        }
    }
    return {{}, Token::Literal};
}

class Renderer {
public:
    explicit Renderer(QString indent) : indent_(std::move(indent)) {}

    bool setSelection(const SnippetSelection& input) {
        constexpr int kMaxSelectedLines = 1024;
        if (input.text.isEmpty() || input.text.size() > kMaxSnippetSelection || input.text.count(u'\n') >= kMaxSelectedLines
            || input.prefix.size() > kMaxSnippetBody || input.indentUnit.size() > kMaxSnippetBody) {
            return false;
        }
        unit_ = input.indentUnit;
        lines_ = input.text.split(u'\n');
        if (lines_.last().isEmpty()) {
            trailingBreak_ = true;
            lines_.removeLast();
        }
        // 選取可從行首或首個非空白字元開始。只移除每行共有、且在選取範圍內的縮排。
        // A block may start at column zero or at the first token. Dedent only the shared, selected prefix.
        const QString outside = leadingWhitespace(input.prefix);
        indent_ = outside;
        if (outside.size() == input.prefix.size()) {
            indent_ += leadingWhitespace(lines_.first());
        }
        for (qsizetype i = 1; i < lines_.size(); ++i) {
            const auto& line = lines_.at(i);
            if (!line.trimmed().isEmpty()) {
                qsizetype common = 0;
                while (common < indent_.size() && common < line.size() && indent_[common] == line[common]) {
                    ++common;
                }
                indent_.truncate(common);
            }
        }
        if (indent_.size() < outside.size()) {
            return false;
        }
        result_.text = indent_.mid(outside.size());
        lines_.first().remove(0, result_.text.size());
        for (qsizetype i = 1; i < lines_.size(); ++i) {
            if (lines_.at(i).startsWith(indent_)) {
                lines_[i].remove(0, indent_.size());
            }
        }
        return true;
    }

    SnippetExpansion render(QString body) {
        if (body.size() > kMaxSnippetBody || indent_.size() > kMaxSnippetBody) {
            return {};
        }
        body.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
        for (qsizetype i = 0; i < body.size();) {
            const QChar ch = body[i];
            if (ch == u'\\' && i + 1 < body.size() && body[i + 1] == u'$') {
                result_.text += u'$';
                i += 2;
            } else if (ch == u'$') {
                if (!placeholder(body, i)) {
                    return {};
                }
            } else {
                result_.text += ch;
                if (ch == u'\n') {
                    result_.text += indent_;
                }
                ++i;
            }
            if (result_.text.size() > kMaxExpandedSnippet) {
                return {};
            }
        }
        if (!lines_.isEmpty() && !usedSelection_) {
            return {};
        }
        if (trailingBreak_) {
            result_.text += u'\n';
        }
        if (result_.text.size() > kMaxExpandedSnippet || (!fields_.contains(0) && !field(0, {}))) {
            return {};
        }
        const auto end = fields_.take(0);
        result_.fields = fields_.values();
        result_.fields.append(end);
        return std::move(result_);
    }

private:
    bool placeholder(const QString& body, qsizetype& at) {
        const auto marker = markerAt(QStringView(body).sliced(at));
        at += marker.name.size();
        switch (marker.token) {
        case Token::Selection:
            return insertSelection();
        case Token::Indent:
            result_.text += unit_;
            return true;
        case Token::End:
            return field(0, {});
        case Token::Literal:
            break;
        }
        int index = 0;
        QString value;
        const auto end = readField(body, at, &index, &value);
        if (end < 0) {
            result_.text += u'$';
            ++at;
            return true;
        }
        at = end;
        return field(index, value);
    }

    bool field(int index, const QString& placeholder) {
        constexpr int kMaxOccurrences = 128;
        if (++occurrences_ > kMaxOccurrences) {
            return false;
        }
        if (defaults_.value(index).isEmpty()) {
            defaults_.insert(index, placeholder);
        }
        const int start = static_cast<int>(result_.text.size());
        result_.text += defaults_.value(index);
        auto& item = fields_[index];
        item.index = index;
        item.ranges.append({start, static_cast<int>(result_.text.size())});
        return true;
    }

    bool insertSelection() {
        if (lines_.isEmpty()) {
            return false;
        }
        // 選取內容是原文，不可把其中的 $1 或 $SELECTION$ 再解析一次。
        // The selected text is literal. Never parse its $1 or $SELECTION$ a second time.
        usedSelection_ = true;
        const auto start = result_.text.lastIndexOf(u'\n') + 1;
        const auto prefix = QStringView(result_.text).sliced(start);
        const auto padding = start > 0 && prefix.trimmed().isEmpty() ? prefix.toString() : indent_;
        result_.text += lines_.first();
        for (qsizetype i = 1; i < lines_.size(); ++i) {
            if (result_.text.size() > kMaxExpandedSnippet) {
                return false;
            }
            result_.text += u'\n';
            if (!lines_.at(i).isEmpty()) {
                result_.text += padding;
                result_.text += lines_.at(i);
            }
        }
        return true;
    }

    SnippetExpansion result_;
    QMap<int, SnippetField> fields_;
    QMap<int, QString> defaults_;
    int occurrences_ = 0;
    QString indent_;
    QString unit_;
    QStringList lines_;
    bool trailingBreak_ = false;
    bool usedSelection_ = false;
};

}  // namespace

SnippetMode snippetMode(const QString& body) {
    for (qsizetype i = 0; i < body.size();) {
        if (body[i] == u'\\' && i + 1 < body.size() && body[i + 1] == u'$') {
            i += 2;
            continue;
        }
        if (body[i] == u'$') {
            const auto marker = markerAt(QStringView(body).sliced(i));
            if (marker.token == Token::Selection) {
                return SnippetMode::Surround;
            }
            if (marker.token != Token::Literal) {
                i += marker.name.size();
                continue;
            }
            int index = 0;
            QString value;
            const auto end = readField(body, i, &index, &value);
            if (end > i) {
                i = end;
                continue;
            }
        }
        ++i;
    }
    return SnippetMode::Insert;
}

SnippetExpansion expandSnippet(const QString& body, const QString& indent) {
    return Renderer(indent).render(body);
}

SnippetExpansion surroundSnippet(const QString& body, const SnippetSelection& selection) {
    Renderer builder({});
    return builder.setSelection(selection) ? builder.render(body) : SnippetExpansion();
}

}  // namespace je
