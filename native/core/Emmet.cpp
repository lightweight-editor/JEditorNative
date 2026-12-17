#include "core/Emmet.h"

#include "core/TextIndent.h"

#include <QHash>
#include <QSet>
#include <QStringList>
#include <utility>

namespace je {
namespace {

constexpr int kMaxDepth = 12;
constexpr int kMaxElements = 100;

struct Attribute {
    QString name;
    std::optional<QString> value;
};

struct Node {
    enum class Kind { Element, Void, Group, Text };
    Kind kind = Kind::Element;
    QString tag;
    QList<Attribute> attributes;
    QString text;
    int count = 1;
    QList<Node> children;

    bool addAttribute(const QString& name, std::optional<QString> value) {
        for (const auto& attribute : std::as_const(attributes)) {
            if (attribute.name.compare(name, Qt::CaseInsensitive) == 0) {
                return false;
            }
        }
        attributes.append({name, std::move(value)});
        return true;
    }
};

QString implicitTag(const QString& parent) {
    static const QHash<QString, QString> tags{{"ul", "li"}, {"ol", "li"}, {"table", "tr"}, {"thead", "tr"},
                                              {"tbody", "tr"}, {"tfoot", "tr"}, {"tr", "td"}, {"select", "option"},
                                              {"optgroup", "option"}, {"p", "span"}, {"span", "span"}};
    return tags.value(parent, QStringLiteral("div"));
}

bool knownTag(Node& node) {
    static const auto tags = QStringLiteral(
        "a abbr address article aside audio b bdi bdo blockquote body button canvas caption cite code colgroup data "
        "datalist dd del details dfn dialog div dl dt em fieldset figcaption figure footer form h1 h2 h3 h4 h5 h6 "
        "head header hgroup html i iframe ins kbd label legend li main map mark menu meter nav noscript ol optgroup "
        "option output p picture pre progress q rp rt ruby s samp section select slot small span strong sub summary "
        "sup table tbody td template textarea tfoot th thead time title tr u ul var video").split(u' ');
    static const auto voidTags = QStringLiteral("area base br col embed hr img input link meta source track wbr").split(u' ');
    if (voidTags.contains(node.tag)) {
        node.kind = Node::Kind::Void;
        return true;
    }
    return tags.contains(node.tag)
           || (node.tag.contains(u'-') && node.tag.front().isLetter() && !node.tag.endsWith(u'-'));
}

class Parser {
public:
    explicit Parser(QStringView text) : text_(text) {}

    bool parse(QList<Node>& roots) { return list(roots, {}, 1) && text_.isEmpty(); }

private:
    QChar next() const { return text_.isEmpty() ? QChar() : text_.front(); }

    bool take(QChar expected) {
        if (next() != expected) {
            return false;
        }
        text_ = text_.sliced(1);
        return true;
    }

    void spaces() {
        while (take(u' ') || take(u'\t')) {
        }
    }

    QString name(QLatin1StringView extra) {
        qsizetype length = 0;
        for (const auto ch : text_) {
            if (!ch.isLetterOrNumber() && !extra.contains(ch)) {
                break;
            }
            ++length;
        }
        const auto result = text_.first(length).toString();
        text_ = text_.sliced(length);
        return result;
    }

    bool delimited(QChar end, QString& value) {
        while (!text_.isEmpty()) {
            if (take(end)) {
                return true;
            }
            if (take(u'\\')) {
                if (text_.isEmpty()) {
                    return false;
                }
                if (next() != end && next() != u'\\') {
                    value += u'\\';
                }
            }
            value += next();
            text_ = text_.sliced(1);
        }
        return false;
    }

    bool attributeValue(QString& value) {
        const auto quote = next();
        if (take(u'"') || take(u'\'')) {
            return delimited(quote, value);
        }
        while (!text_.isEmpty() && !next().isSpace() && next() != u']') {
            if (QLatin1StringView("=\"'<>`").contains(next())) {
                return false;
            }
            value += next();
            text_ = text_.sliced(1);
        }
        return !value.isEmpty();
    }

    bool attributes(Node& node) {
        spaces();
        do {
            const auto key = name(QLatin1StringView("-_:"));
            if (key.isEmpty() || (!key.front().isLetter() && key.front() != u'_')) {
                return false;
            }
            std::optional<QString> value;
            if (take(u'=') && !attributeValue(value.emplace())) {
                return false;
            }
            if ((!value && key.compare("id", Qt::CaseInsensitive) == 0) || !node.addAttribute(key, std::move(value))) {
                return false;
            }
            if (take(u']')) {
                return true;
            }
            if (!next().isSpace()) {
                return false;
            }
            spaces();
        } while (!take(u']'));
        return true;
    }

    bool element(Node& node, const QString& parent) {
        node.tag = name(QLatin1StringView("-"));
        if (node.tag.isEmpty()) {
            if (!QLatin1StringView(".#[").contains(next())) {
                return false;
            }
            node.tag = implicitTag(parent);
        }
        if (!knownTag(node)) {
            return false;
        }
        qsizetype classIndex = -1;
        while (!text_.isEmpty() && QLatin1StringView(".#[").contains(next())) {
            if (take(u'[')) {
                if (!attributes(node)) {
                    return false;
                }
                continue;
            }
            const bool id = next() == u'#';
            text_ = text_.sliced(1);
            const auto selector = name(QLatin1StringView("-_$"));
            if (selector.isEmpty() || selector.front().isDigit()) {
                return false;
            }
            if (!id && classIndex >= 0) {
                *node.attributes[classIndex].value += u' ' + selector;
            } else if (!node.addAttribute(id ? "id" : "class", selector)) {
                return false;
            } else if (!id) {
                classIndex = node.attributes.size() - 1;
            }
        }
        return true;
    }

    bool repeat(Node& node) {
        if (!take(u'*')) {
            return true;
        }
        if (next() == u'0') {
            return false;
        }
        node.count = 0;
        while (next() >= u'0' && next() <= u'9') {
            node.count = node.count * 10 + next().digitValue();
            if (node.count > kMaxElements) {
                return false;
            }
            text_ = text_.sliced(1);
        }
        return node.count > 0;
    }

    bool readNode(Node& node, const QString& parent, int depth) {
        if (take(u'(')) {
            node.kind = Node::Kind::Group;
            return list(node.children, parent, depth + 1) && take(u')') && repeat(node);
        }
        if (take(u'{')) {
            node.kind = Node::Kind::Text;
            return delimited(u'}', node.text) && !node.text.isEmpty() && repeat(node);
        }
        if (!element(node, parent)) {
            return false;
        }
        const bool repeated = next() == u'*';
        if (!repeat(node)) {
            return false;
        }
        if (take(u'{') && (node.kind == Node::Kind::Void || !delimited(u'}', node.text))) {
            return false;
        }
        return repeated || repeat(node);
    }

    bool list(QList<Node>& nodes, const QString& parent, int depth) {
        if (depth > kMaxDepth) {
            return false;
        }
        for (;;) {
            auto& node = nodes.emplaceBack();
            if (!readNode(node, parent, depth)) {
                return false;
            }
            if (take(u'>')) {
                if (node.kind != Node::Kind::Element || !node.text.isEmpty() || !list(node.children, node.tag, depth + 1)) {
                    return false;
                }
                // 每個 ^ 都只退出一層。括號內不能攀到群組外。
                // Each ^ returns one level. A climb cannot escape its enclosing group.
                if (take(u'^')) {
                    if (next() == u'^') {
                        return true;
                    }
                    continue;
                }
            }
            if (!take(u'+')) {
                return true;
            }
        }
    }

    QStringView text_;
};

QString numbered(const QString& value, int index) {
    QString result;
    for (qsizetype i = 0; i < value.size();) {
        if (value[i] == u'\\' && i + 1 < value.size() && value[i + 1] == u'$') {
            result += u'$';
            i += 2;
        } else if (value[i] == u'$') {
            const auto start = i;
            while (i < value.size() && value[i] == u'$') {
                ++i;
            }
            result += QString::number(index).rightJustified(i - start, u'0');
        } else {
            result += value[i++];
        }
    }
    return result.toHtmlEscaped();
}

class Writer {
public:
    explicit Writer(const QString& unit) : unit_(unit) {}

    std::optional<EmmetExpansion> render(const QList<Node>& roots, const QString& indent) {
        if (!list(roots, indent, 1)) {
            return std::nullopt;
        }
        return EmmetExpansion{text_, caret_.value_or(static_cast<int>(text_.size()))};
    }

private:
    bool list(const QList<Node>& nodes, const QString& indent, int outer) {
        for (const auto& node : nodes) {
            for (int copy = 1; copy <= node.count; ++copy) {
                const int index = node.count == 1 ? outer : copy;
                if (node.kind == Node::Kind::Group) {
                    if (!list(node.children, indent, index)) {
                        return false;
                    }
                } else if (++emitted_ > kMaxElements || !renderNode(node, indent, index)) {
                    return false;
                }
            }
        }
        return true;
    }

    bool openingTag(const Node& node, int index) {
        text_ += u'<' + node.tag;
        for (const auto& attribute : node.attributes) {
            text_ += u' ' + attribute.name;
            if (attribute.value) {
                const auto value = numbered(*attribute.value, index);
                if (attribute.name.compare("id", Qt::CaseInsensitive) == 0) {
                    if (ids_.contains(value) || value.isEmpty()) {
                        return false;
                    }
                    ids_.insert(value);
                }
                text_ += QStringLiteral("=\"");
                if (!caret_ && value.isEmpty()) {
                    caret_ = static_cast<int>(text_.size());
                }
                text_ += value + u'"';
            }
        }
        text_ += u'>';
        return text_.size() <= kEmmetMaxOutput;
    }

    bool renderNode(const Node& node, const QString& indent, int index) {
        if (!text_.isEmpty()) {
            text_ += u'\n';
        }
        text_ += indent;
        if (node.kind == Node::Kind::Text) {
            text_ += numbered(node.text, index);
            return text_.size() <= kEmmetMaxOutput;
        }
        if (!openingTag(node, index)) {
            return false;
        }
        if (node.kind == Node::Kind::Void) {
            return true;
        }
        if (!node.children.isEmpty()) {
            if (!list(node.children, indent + unit_, index)) {
                return false;
            }
            text_ += u'\n' + indent;
        } else if (!node.text.isEmpty()) {
            text_ += numbered(node.text, index);
        } else if (!caret_) {
            caret_ = static_cast<int>(text_.size());
        }
        text_ += QStringLiteral("</") + node.tag + u'>';
        return text_.size() <= kEmmetMaxOutput;
    }

    const QString& unit_;
    QString text_;
    int emitted_ = 0;
    std::optional<int> caret_;
    QSet<QString> ids_;
};

}  // namespace

std::optional<EmmetExpansion> expandHtmlLine(const QString& line, const QString& indentUnit) {
    if (line.size() > kEmmetMaxLine || indentUnit.size() > kEmmetMaxLine || line.contains(u'\n') || line.contains(u'\r')) {
        return std::nullopt;
    }
    const QString indent = leadingWhitespace(line);
    QList<Node> roots;
    if (!Parser(QStringView(line).sliced(indent.size())).parse(roots)) {
        return std::nullopt;
    }
    return Writer(indentUnit).render(roots, indent);
}

}  // namespace je
