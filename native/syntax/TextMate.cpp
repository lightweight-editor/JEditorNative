#include "syntax/TextMateData.h"

#include <QHash>
#include <QJsonArray>
#include <QSet>

#include <algorithm>
#include <optional>
#include <utility>

namespace je::textmate {
namespace {

constexpr int kMaxPatterns = 2048;
constexpr int kMaxPatternDepth = 48;
constexpr int kMaxExpandedPatterns = 65536;
constexpr int kMaxRegexUnits = 8192;
constexpr int kMaxCaptures = 32;
constexpr int kMaxFileTypes = 128;
constexpr int kMaxTypeLength = 128;

TokenStyle styleForScope(const QString& name) {
    static constexpr std::pair<QStringView, TokenStyle> names[] = {
        {u"constant.character.escape", TokenStyle::Escape}, {u"constant.numeric", TokenStyle::Number},
        {u"constant.language", TokenStyle::ConstantBuiltin}, {u"keyword.operator", TokenStyle::Operator},
        {u"storage", TokenStyle::Keyword}, {u"support.function", TokenStyle::FunctionBuiltin},
        {u"entity.name.function", TokenStyle::Function}, {u"entity.name.tag", TokenStyle::Type},
        {u"entity.name", TokenStyle::Type}, {u"entity.other.attribute-name", TokenStyle::Property},
        {u"support.type", TokenStyle::Type}, {u"support.class", TokenStyle::Type},
        {u"support.constant", TokenStyle::ConstantBuiltin}, {u"variable.language", TokenStyle::VariableBuiltin},
        {u"variable.other.property", TokenStyle::Property}, {u"meta.annotation", TokenStyle::Decorator},
        {u"markup.heading", TokenStyle::Keyword}, {u"markup.raw", TokenStyle::String},
    };
    for (const auto& [prefix, style] : names) {
        if (name.startsWith(prefix) && (name.size() == prefix.size() || name.at(prefix.size()) == u'.')) {
            return style;
        }
    }
    return styleForCapture(name);
}

QList<Capture> captures(const QJsonObject& object, const QString& field) {
    const auto map = object.value(object.contains(field) ? field : QStringLiteral("captures")).toObject();
    QList<Capture> result;
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
        bool ok = false;
        const int group = it.key().toInt(&ok);
        const auto style = styleForScope(it.value().toObject().value("name").toString());
        if (ok && group >= 0 && group < kMaxCaptures && style != TokenStyle::None) {
            result.append({group, style});
        }
    }
    std::sort(result.begin(), result.end(), [](const Capture& left, const Capture& right) {
        return left.group < right.group;
    });
    return result;
}

std::optional<Rule> readRule(const QJsonObject& object) {
    if (object.value("disabled").toBool() || object.value("disabled").toInt() != 0) {
        return std::nullopt;
    }
    Rule rule;
    rule.reference = object.value("include").toString();
    if (!rule.reference.isEmpty()) {
        rule.kind = Rule::Kind::Include;
        return rule;
    }
    const auto match = object.value("match").toString();
    const auto begin = object.value("begin").toString();
    if (match.isEmpty() && begin.isEmpty()) {
        return rule;
    }
    rule.start = compilePattern(match.isEmpty() ? begin : match);
    if (rule.start.pattern().isEmpty()) {
        return std::nullopt;
    }
    rule.style = styleForScope(object.value("name").toString());
    if (!match.isEmpty()) {
        rule.kind = Rule::Kind::Match;
        rule.openCaptures = captures(object, QStringLiteral("captures"));
        return rule;
    }
    rule.kind = Rule::Kind::Region;
    rule.content = styleForScope(object.value("contentName").toString());
    const auto end = object.value("end").toString();
    const auto expanded = expandEnd(end, {});
    rule.end = compilePattern(expanded);
    if (rule.end.pattern().isEmpty()) {
        return std::nullopt;
    }
    if (expanded != end) {
        rule.endTemplate = end;
    }
    rule.applyEndLast = object.value("applyEndPatternLast").toBool() || object.value("applyEndPatternLast").toInt() != 0;
    rule.openCaptures = captures(object, QStringLiteral("beginCaptures"));
    rule.closeCaptures = captures(object, QStringLiteral("endCaptures"));
    return rule;
}

class Compiler final {
public:
    explicit Compiler(const std::atomic_bool* cancel) : cancel_(cancel) {}

    std::shared_ptr<const Program> build(const QJsonObject& root) {
        program_->scope = root.value("scopeName").toString().trimmed();
        program_->name = root.value("name").toString(program_->scope).trimmed();
        for (const auto& item : root.value("fileTypes").toArray()) {
            const auto type = item.toString().trimmed();
            if (!type.isEmpty() && type.size() <= kMaxTypeLength && program_->types.size() < kMaxFileTypes) {
                program_->types.append(type);
            }
        }
        if (program_->scope.isEmpty() || program_->scope.size() > kMaxTypeLength || add(root, 0) != 0) {
            return {};
        }
        const auto repository = root.value("repository").toObject();
        for (auto it = repository.constBegin(); it != repository.constEnd() && !stopped(); ++it) {
            repository_.insert(it.key(), add(it.value().toObject(), 0));
        }
        for (int i = 0; i < program_->rules.size() && !stopped(); ++i) {
            auto& rule = program_->rules[i];
            if (i == 0 || rule.kind == Rule::Kind::Region) {
                QSet<int> seen;
                QList<int> choices;
                for (const int child : std::as_const(rule.patterns)) {
                    expand(child, choices, seen, 0);
                }
                rule.patterns = std::move(choices);
            }
        }
        return stopped() || program_->rules.first().patterns.isEmpty() ? nullptr : program_;
    }

private:
    bool stopped() const { return exceeded_ || (cancel_ && cancel_->load()); }

    int add(const QJsonObject& object, int depth) {
        if (depth > kMaxPatternDepth || ++count_ > kMaxPatterns) {
            exceeded_ = true;
        }
        if (stopped()) {
            return -1;
        }
        const auto rule = readRule(object);
        if (!rule) {
            return -1;
        }
        const int index = static_cast<int>(program_->rules.size());
        program_->rules.append(*rule);
        for (const auto& item : object.value("patterns").toArray()) {
            const int child = add(item.toObject(), depth + 1);
            if (stopped()) {
                return -1;
            }
            if (child >= 0) {
                program_->rules[index].patterns.append(child);
            }
        }
        return index;
    }

    int resolve(const QString& reference) const {
        if (reference == QStringLiteral("$self") || reference == QStringLiteral("$base") || reference == program_->scope) {
            return 0;
        }
        if (reference.startsWith(u'#')) {
            return repository_.value(reference.mid(1), -1);
        }
        if (reference.startsWith(program_->scope + u'#')) {
            return repository_.value(reference.mid(program_->scope.size() + 1), -1);
        }
        return -1;
    }

    // 一個比對位置只考慮各條規則的首次引用，保留原順序並阻止循環 include。
    // At each level retain the first reference to a rule. This preserves priority and breaks include cycles.
    void expand(int index, QList<int>& choices, QSet<int>& seen, int depth) {
        if (stopped() || index < 0 || seen.contains(index)) {
            return;
        }
        if (depth > kMaxPatternDepth || ++expanded_ > kMaxExpandedPatterns) {
            exceeded_ = true;
            return;
        }
        seen.insert(index);
        const auto& rule = program_->rules.at(index);
        if (rule.kind == Rule::Kind::Include) {
            expand(resolve(rule.reference), choices, seen, depth + 1);
        } else if (rule.kind == Rule::Kind::Group) {
            for (const int child : rule.patterns) {
                expand(child, choices, seen, depth + 1);
            }
        } else {
            choices.append(index);
        }
    }

    const std::atomic_bool* cancel_;
    std::shared_ptr<Program> program_ = std::make_shared<Program>();
    QHash<QString, int> repository_;
    bool exceeded_ = false;
    int count_ = 0;
    int expanded_ = 0;
};

}  // namespace

QRegularExpression compilePattern(const QString& source) {
    if (source.isEmpty() || source.size() > kMaxRegexUnits || source.contains(QStringLiteral("\\C"))) {
        return {};
    }
    const auto limits = QStringLiteral("(*LIMIT_MATCH=30000)(*LIMIT_DEPTH=256)(*LIMIT_HEAP=1024)");
    const QRegularExpression pattern(limits + source, QRegularExpression::UseUnicodePropertiesOption);
    return pattern.isValid() ? pattern : QRegularExpression{};
}

QString expandEnd(const QString& source, const QRegularExpressionMatch& begin) {
    QString result;
    for (qsizetype i = 0; i < source.size(); ++i) {
        if (source.at(i) != u'\\' || i + 1 == source.size()) {
            result += source.at(i);
        } else {
            const auto next = source.at(++i);
            if (next >= u'1' && next <= u'9') {
                const auto capture = begin.hasMatch() ? begin.captured(next.digitValue()) : QStringLiteral("x");
                result += QRegularExpression::escape(capture);
            } else {
                result += u'\\';
                result += next;
            }
        }
        if (result.size() > kMaxRegexUnits) {
            return {};
        }
    }
    return result;
}

}  // namespace je::textmate

namespace je {

TextMateGrammar::TextMateGrammar(std::shared_ptr<const textmate::Program> program) : program_(std::move(program)) {}

std::shared_ptr<const TextMateGrammar> TextMateGrammar::compile(const QByteArray& source, QString* error,
                                                               const std::atomic_bool* cancel) {
    if (error) {
        error->clear();
    }
    if (cancel && cancel->load()) {
        return {};
    }
    auto program = textmate::Compiler(cancel).build(textmate::readSource(source, error));
    if (!program) {
        if (error && error->isEmpty()) {
            *error = QStringLiteral("missing scopeName, no supported patterns or grammar limits exceeded");
        }
        return {};
    }
    return std::shared_ptr<const TextMateGrammar>(new TextMateGrammar(std::move(program)));
}

const QString& TextMateGrammar::scopeName() const { return program_->scope; }
const QString& TextMateGrammar::name() const { return program_->name; }
const QStringList& TextMateGrammar::fileTypes() const { return program_->types; }

}  // namespace je
