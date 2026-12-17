#include "core/Emmet.h"

#include "core/TextIndent.h"

#include <QHash>
#include <QRegularExpression>
#include <QStringList>

namespace je {
namespace {

constexpr int kMaxDeclarations = 16;

enum class Value { Length, SignedLength, Number, Integer, Colour, Ratio, LineHeight };
struct Property {
    QString name;
    Value kind = Value::Length;
    int components = 1;
};

const QHash<QString, Property>& properties() {
    static const QHash<QString, Property> rules{
        {"m", {"margin", Value::SignedLength, 4}}, {"mt", {"margin-top", Value::SignedLength}},
        {"mr", {"margin-right", Value::SignedLength}}, {"mb", {"margin-bottom", Value::SignedLength}},
        {"ml", {"margin-left", Value::SignedLength}}, {"p", {"padding", Value::Length, 4}},
        {"pt", {"padding-top"}}, {"pr", {"padding-right"}}, {"pb", {"padding-bottom"}}, {"pl", {"padding-left"}},
        {"w", {"width"}}, {"h", {"height"}}, {"maw", {"max-width"}}, {"mah", {"max-height"}},
        {"miw", {"min-width"}}, {"mih", {"min-height"}}, {"fz", {"font-size"}},
        {"lh", {"line-height", Value::LineHeight}}, {"fw", {"font-weight", Value::Integer}},
        {"ls", {"letter-spacing", Value::SignedLength}}, {"ti", {"text-indent", Value::SignedLength}},
        {"t", {"top", Value::SignedLength}}, {"r", {"right", Value::SignedLength}},
        {"b", {"bottom", Value::SignedLength}}, {"l", {"left", Value::SignedLength}},
        {"gap", {"gap", Value::Length, 2}}, {"cg", {"column-gap"}}, {"rg", {"row-gap"}},
        {"z", {"z-index", Value::Integer}}, {"op", {"opacity", Value::Ratio}}, {"ord", {"order", Value::Integer}},
        {"flx", {"flex", Value::Number}}, {"fxg", {"flex-grow", Value::Number}}, {"fxs", {"flex-shrink", Value::Number}},
        {"fxb", {"flex-basis"}}, {"bdrs", {"border-radius", Value::Length, 4}}, {"bdw", {"border-width", Value::Length, 4}},
        {"c", {"color", Value::Colour}}, {"bg", {"background", Value::Colour}}, {"bgc", {"background-color", Value::Colour}},
        {"bdc", {"border-color", Value::Colour}}, {"olc", {"outline-color", Value::Colour}},
    };
    return rules;
}

QString fixedDeclaration(QString abbreviation) {
    static const QHash<QString, QString> declarations{
        {"db", "display: block"}, {"dn", "display: none"}, {"di", "display: inline"},
        {"dib", "display: inline-block"}, {"df", "display: flex"}, {"dif", "display: inline-flex"},
        {"dg", "display: grid"}, {"dig", "display: inline-grid"}, {"dt", "display: table"},
        {"posa", "position: absolute"}, {"posr", "position: relative"}, {"posf", "position: fixed"},
        {"poss", "position: static"}, {"posst", "position: sticky"}, {"ovh", "overflow: hidden"},
        {"ova", "overflow: auto"}, {"ovs", "overflow: scroll"}, {"ovv", "overflow: visible"},
        {"fl", "float: left"}, {"fll", "float: left"}, {"flr", "float: right"}, {"clb", "clear: both"},
        {"tac", "text-align: center"}, {"tal", "text-align: left"}, {"tar", "text-align: right"},
        {"taj", "text-align: justify"}, {"tdn", "text-decoration: none"}, {"tdu", "text-decoration: underline"},
        {"ttu", "text-transform: uppercase"}, {"ttc", "text-transform: capitalize"}, {"ttl", "text-transform: lowercase"},
        {"fwb", "font-weight: bold"}, {"fwn", "font-weight: normal"}, {"fsi", "font-style: italic"},
        {"fsn", "font-style: normal"}, {"whsnw", "white-space: nowrap"}, {"vam", "vertical-align: middle"},
        {"bd", "border: 1px solid #000"}, {"bdn", "border: none"}, {"bgn", "background: none"},
        {"bgct", "background-color: transparent"}, {"bxz", "box-sizing: border-box"}, {"bxzbb", "box-sizing: border-box"},
        {"curp", "cursor: pointer"}, {"pen", "pointer-events: none"}, {"usn", "user-select: none"},
        {"ma", "margin: auto"}, {"wa", "width: auto"}, {"ha", "height: auto"}, {"lisn", "list-style: none"},
        {"jcc", "justify-content: center"}, {"jcsb", "justify-content: space-between"}, {"jcsa", "justify-content: space-around"},
        {"jcse", "justify-content: space-evenly"}, {"jcfs", "justify-content: flex-start"}, {"jcfe", "justify-content: flex-end"},
        {"aic", "align-items: center"}, {"aifs", "align-items: flex-start"}, {"aife", "align-items: flex-end"},
        {"fxdc", "flex-direction: column"}, {"fxdr", "flex-direction: row"}, {"fxww", "flex-wrap: wrap"},
        {"fxwn", "flex-wrap: nowrap"}, {"fx1", "flex: 1"},
    };
    const auto colon = abbreviation.indexOf(u':');
    if (colon > 0 && colon + 1 < abbreviation.size()) {
        static const auto prefixes = QStringLiteral("d pos ov fl cl ta td tt fw fs whs va bd bg bgc bxz cur pe us m w h lis jc ai fxd fxw").split(u' ');
        if (prefixes.contains(abbreviation.left(colon))) {
            abbreviation.remove(colon, 1);
        }
    }
    return declarations.value(abbreviation);
}

QString colour(QString value) {
    static const QRegularExpression hex(QStringLiteral(R"(^#[0-9A-Fa-f]{1,8}$)"));
    if (!hex.match(value).hasMatch()) {
        return {};
    }
    const auto digits = value.size() - 1;
    if (digits == 1 || digits == 2) {
        return u'#' + value.mid(1).repeated(3);
    }
    return digits == 3 || digits == 4 || digits == 6 || digits == 8 ? value : QString();
}

QString dimension(const Property& property, const QString& number, QString unit) {
    const double value = number.toDouble();
    if (property.kind == Value::Integer) {
        constexpr int kMaxFontWeight = 1000;
        if (property.name == "font-weight" && (value < 1 || value > kMaxFontWeight)) {
            return {};
        }
        return unit.isEmpty() && !number.contains(u'.') ? number : QString();
    }
    if (value < 0 && property.kind != Value::SignedLength) {
        return {};
    }
    if (property.kind == Value::Ratio || property.kind == Value::Number) {
        return unit.isEmpty() && (property.kind == Value::Number || value <= 1) ? number : QString();
    }
    if (unit.isEmpty() && value != 0 && property.kind != Value::LineHeight) {
        unit = number.contains(u'.') ? QStringLiteral("em") : QStringLiteral("px");
    }
    static const QHash<QString, QString> suffixes{{"p", "%"}, {"e", "em"}, {"r", "rem"}, {"x", "ex"}};
    return number + suffixes.value(unit, unit);
}

QString numericValues(const Property& property, const QString& source) {
    static const QRegularExpression term(QStringLiteral(
        R"re((?:auto|a|(-?(?:\d{1,8}(?:\.\d{1,8})?|\.\d{1,8}))(px|%|rem|em|ex|pt|pc|in|cm|mm|vh|vw|vmin|vmax|ch|[perx])?))re"));
    QStringList values;
    qsizetype offset = 0;
    while (offset < source.size() && values.size() < property.components) {
        const auto match = term.match(source, offset, QRegularExpression::NormalMatch,
                                      QRegularExpression::AnchorAtOffsetMatchOption);
        if (!match.hasMatch()) {
            return {};
        }
        const bool automatic = match.capturedStart(1) < 0;
        if (automatic && !property.name.startsWith("margin") && property.name != "width" && property.name != "height") {
            return {};
        }
        const auto value = automatic ? QStringLiteral("auto") : dimension(property, match.captured(1), match.captured(2));
        if (value.isEmpty()) {
            return {};
        }
        values.append(value);
        offset = match.capturedEnd();
        if (offset == source.size()) {
            return values.join(u' ');
        }
        if (source.at(offset++) != u'-') {
            return {};
        }
    }
    return {};
}

QString declaration(const QString& abbreviation) {
    if (const auto fixed = fixedDeclaration(abbreviation); !fixed.isEmpty()) {
        return fixed;
    }
    qsizetype split = 0;
    while (split < abbreviation.size() && abbreviation[split].isLetter()) {
        ++split;
    }
    const auto property = properties().constFind(abbreviation.left(split));
    if (property == properties().cend()) {
        return {};
    }
    const auto source = abbreviation.mid(split);
    QString result = property->name + QStringLiteral(": ");
    if (source.isEmpty()) {
        return result;
    }
    const QString value = property->kind == Value::Colour ? colour(source) : numericValues(*property, source);
    return value.isEmpty() ? QString() : result + value;
}

}  // namespace

std::optional<EmmetExpansion> expandCssLine(const QString& line) {
    if (line.size() > kEmmetMaxLine || line.contains(u'\n') || line.contains(u'\r')) {
        return std::nullopt;
    }
    const auto indent = leadingWhitespace(line);
    const auto parts = line.mid(indent.size()).split(u'+');
    if (parts.size() > kMaxDeclarations) {
        return std::nullopt;
    }
    QString text;
    std::optional<int> caret;
    for (auto part : parts) {
        const bool important = part.endsWith(u'!');
        if (important) {
            part.chop(1);
        }
        const auto rendered = declaration(part);
        if (rendered.isEmpty()) {
            return std::nullopt;
        }
        if (!text.isEmpty()) {
            text += u'\n';
        }
        text += indent + rendered;
        if (rendered.endsWith(u' ') && !caret) {
            caret = static_cast<int>(text.size());
        }
        text += important ? QStringLiteral(" !important;") : QStringLiteral(";");
        if (text.size() > kEmmetMaxOutput) {
            return std::nullopt;
        }
    }
    return EmmetExpansion{text, caret.value_or(static_cast<int>(text.size()))};
}

}  // namespace je
