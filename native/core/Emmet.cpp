#include "core/Emmet.h"

#include "core/TextIndent.h"

#include <QRegularExpression>
#include <QStringList>

namespace je {

namespace {

// 連乘的節點數可能呈指數成長 / Nested multipliers can grow exponentially.
constexpr int kMaxLine = 256;
constexpr int kMaxDepth = 12;
constexpr int kMaxElements = 100;
constexpr int kMaxOutput = 32768;

struct Element {
    QString tag;
    QString attributes;
    int count = 1;
    bool empty = false;
};

std::optional<Element> parseElement(const QString& token, int copies) {
    static const QRegularExpression pattern(QStringLiteral(
        R"re(^([a-z][a-z0-9]*)?((?:[.#][a-zA-Z_][a-zA-Z0-9_-]*)*)(?:\*([1-9][0-9]{0,2}))?$)re"));
    static const auto tags = QStringLiteral(
        "a abbr article aside audio b blockquote body button canvas caption code data datalist dd details dialog div dl dt "
        "em fieldset figcaption figure footer form h1 h2 h3 h4 h5 h6 head header html i iframe label legend li main mark "
        "nav ol option p picture pre section select small span strong summary table tbody td textarea tfoot th thead "
        "time title tr u ul video").split(u' ');
    static const auto voidTags = QStringLiteral("area base br col embed hr img input link meta source track wbr").split(u' ');
    const auto match = pattern.match(token);
    if (!match.hasMatch() || (match.captured(1).isEmpty() && match.captured(2).isEmpty())) {
        return std::nullopt;
    }
    Element element;
    element.tag = match.captured(1).isEmpty() ? QStringLiteral("div") : match.captured(1);
    element.empty = voidTags.contains(element.tag);
    if (!element.empty && !tags.contains(element.tag)) {
        return std::nullopt;
    }
    element.count = match.captured(3).isEmpty() ? 1 : match.captured(3).toInt();
    static const QRegularExpression selector(QStringLiteral(R"re(([.#])([^.#]+))re"));
    auto fields = selector.globalMatch(match.captured(2));
    QStringList classes;
    while (fields.hasNext()) {
        const auto field = fields.next();
        if (field.captured(1) == QStringLiteral(".")) {
            classes.append(field.captured(2));
        } else if (!element.attributes.isEmpty() || copies * element.count > 1) {
            return std::nullopt;
        } else {
            element.attributes = QStringLiteral(" id=\"%1\"").arg(field.captured(2));
        }
    }
    if (!classes.isEmpty()) {
        element.attributes += QStringLiteral(" class=\"%1\"").arg(classes.join(u' '));
    }
    return element;
}

}  // namespace

std::optional<HtmlExpansion> expandHtmlLine(const QString& line, const QString& indentUnit) {
    if (line.size() > kMaxLine) {
        return std::nullopt;
    }
    QString indent = leadingWhitespace(line);
    const QStringList parts = line.mid(indent.size()).split(u'>');
    if (parts.size() > kMaxDepth) {
        return std::nullopt;
    }
    QList<Element> elements;
    int copies = 1;
    int total = 0;
    for (const auto& token : parts) {
        const auto element = parseElement(token, copies);
        if (!element || (!elements.isEmpty() && elements.last().empty)) {
            return std::nullopt;
        }
        copies *= element->count;
        total += copies;
        if (total > kMaxElements) {
            return std::nullopt;
        }
        elements.append(*element);
        indent += indentUnit;
    }

    HtmlExpansion result;
    for (auto it = elements.crbegin(); it != elements.crend(); ++it) {
        indent.chop(indentUnit.size());
        QString block = indent + u'<' + it->tag + it->attributes + u'>';
        result.caret += static_cast<int>(block.size());
        if (!result.text.isEmpty()) {
            ++result.caret;
            block += u'\n' + result.text + u'\n' + indent;
        }
        if (!it->empty) {
            block += QStringLiteral("</%1>").arg(it->tag);
        }
        if ((block.size() + 1) * it->count > kMaxOutput) {
            return std::nullopt;
        }
        result.text = (block + u'\n').repeated(it->count);
        result.text.chop(1);
    }
    return result;
}

}  // namespace je
