#include "core/WorkflowData_p.h"

#include "core/JsonPathInternal.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QSet>
#include <yaml.h>

namespace je::workflow {

const Value& Value::at(const QString& name) const {
    if (type == Object) {
        for (const auto& item : items) {
            if (item.key == name) return item;
        }
    }
    static const Value missing;
    return missing;
}

namespace {

QString tr(const char* message) {
    return QCoreApplication::translate("WorkflowData", message);
}

QString invalid(int line, const QString& reason) {
    return tr("Line %1 · %2").arg(line).arg(reason);
}

QString nesting(int line) {
    return invalid(line, tr("Use at most 16 levels of lists and objects."));
}

QString duplicate(int line, const QString& key) {
    const auto field = validId(key) ? key : QStringLiteral("…");
    return invalid(line, tr("Duplicate key · %1").arg(field));
}

class JsonReader {
public:
    Document read(const QByteArray& data) {
        text_ = QString::fromUtf8(data);
        JsonPathError error;
        if (!jsonpath::parseDocument(text_, false, &nodes_, error, cancelled_)) return {{}, error.message};
        Document out;
        out.error = value(out.root, 0, 0);
        return out;
    }

private:
    QString text_;
    QList<jsonpath::Node> nodes_;
    const std::atomic_bool cancelled_{false};

    QString value(Value& out, int index, int depth) const {
        const auto& node = nodes_.at(index);
        out.line = node.line;
        out.key = node.key;
        if (node.type == JsonPathType::String) {
            out.type = Value::String;
            int cursor = node.start;
            jsonpath::readString(text_, cursor, &out.text, cancelled_);
        } else if (node.type == JsonPathType::Array || node.type == JsonPathType::Object) {
            if (depth == WorkflowLimits::kDepth) return nesting(node.line);
            out.type = node.type == JsonPathType::Array ? Value::Array : Value::Object;
            QSet<QString> keys;
            for (int i = index + 1; i < node.after; i = nodes_.at(i).after) {
                const auto& child = nodes_.at(i);
                if (out.type == Value::Object) {
                    if (keys.contains(child.key)) return duplicate(child.line, child.key);
                    keys.insert(child.key);
                }
                const auto issue = value(out.items.emplaceBack(), i, depth + 1);
                if (!issue.isEmpty()) return issue;
            }
        } else {
            out.type = node.type == JsonPathType::Number ? Value::Number : Value::Other;
            out.text = text_.sliced(node.start, node.end - node.start);
        }
        return {};
    }
};

Value::Type scalarType(const QString& value) {
    static const QRegularExpression reserved(QStringLiteral(R"(\A(?:~|null|Null|NULL|true|True|TRUE|false|False|FALSE)\z)"));
    static const QRegularExpression number(QStringLiteral(
        R"(\A(?:[-+]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][-+]?[0-9]+)?|0x[\da-fA-F]+|0o[0-7]+|[-+]?\.(?:inf|Inf|INF|nan|NaN|NAN))\z)"));
    if (value.isEmpty() || value.contains(reserved)) return Value::Other;
    return value.contains(number) ? Value::Number : Value::String;
}

// 只讀取事件，不建構或解析物件引用。只在純量未加引號時判斷型別。
// Events keep tags, aliases and positions visible. Resolve types only for unquoted scalars.
class YamlReader {
public:
    YamlReader() = default;
    YamlReader(const YamlReader&) = delete;
    ~YamlReader() {
        yaml_event_delete(&event_);
        if (ready_) yaml_parser_delete(&parser_);
    }

    Document read(const QByteArray& bytes) {
        ready_ = yaml_parser_initialize(&parser_) != 0;
        if (!ready_) return {{}, tr("Cannot read YAML.")};
        yaml_parser_set_encoding(&parser_, YAML_UTF8_ENCODING);
        yaml_parser_set_input_string(&parser_, reinterpret_cast<const unsigned char*>(bytes.constData()), bytes.size());
        Value root;
        if (advance() && event_.type == YAML_STREAM_START_EVENT && advance() && event_.type == YAML_DOCUMENT_START_EVENT
            && !event_.data.document_start.version_directive && !event_.data.document_start.tag_directives.start
            && advance() && value(root, 0) && advance() && event_.type == YAML_DOCUMENT_END_EVENT
            && advance() && event_.type == YAML_STREAM_END_EVENT) return {root, {}};
        if (error_.isEmpty()) error_ = invalid(line(), tr("Use a single YAML document without directives, tags, anchors, aliases or merge keys."));
        return {{}, error_};
    }

private:
    yaml_parser_t parser_{};
    yaml_event_t event_{};
    bool ready_ = false;
    QString error_;

    int line() const {
        return static_cast<int>(event_.start_mark.line) + 1;
    }

    bool advance() {
        yaml_event_delete(&event_);
        if (yaml_parser_parse(&parser_, &event_)) return true;
        error_ = invalid(static_cast<int>(parser_.problem_mark.line) + 1, tr("Invalid YAML."));
        return false;
    }

    bool scalar(Value& out) {
        const auto& item = event_.data.scalar;
        if (item.anchor || item.tag) return false;
        out.text = QString::fromUtf8(reinterpret_cast<const char*>(item.value), static_cast<qsizetype>(item.length));
        out.type = item.style == YAML_PLAIN_SCALAR_STYLE ? scalarType(out.text) : Value::String;
        return true;
    }

    bool key(Value& item, QSet<QString>& keys) {
        Value name;
        if (event_.type != YAML_SCALAR_EVENT || !scalar(name) || name.type != Value::String) {
            error_ = invalid(line(), tr("YAML keys must be plain or quoted text."));
            return false;
        }
        if (name.text == "<<") return false;
        if (keys.contains(name.text)) {
            error_ = duplicate(line(), name.text);
            return false;
        }
        keys.insert(name.text);
        item.key = name.text;
        return advance();
    }

    bool value(Value& out, int depth) {
        out.line = line();
        if (event_.type == YAML_SCALAR_EVENT) return scalar(out);
        if (event_.type == YAML_MAPPING_START_EVENT && !event_.data.mapping_start.tag && !event_.data.mapping_start.anchor) {
            out.type = Value::Object;
        } else if (event_.type == YAML_SEQUENCE_START_EVENT && !event_.data.sequence_start.tag && !event_.data.sequence_start.anchor) {
            out.type = Value::Array;
        } else return false;
        if (depth == WorkflowLimits::kDepth) {
            error_ = nesting(line());
            return false;
        }
        QSet<QString> keys;
        while (advance()) {
            if (event_.type == YAML_MAPPING_END_EVENT || event_.type == YAML_SEQUENCE_END_EVENT) return true;
            Value item;
            if (out.type == Value::Object && !key(item, keys)) return false;
            if (!value(item, depth + 1)) return false;
            out.items.append(std::move(item));
        }
        return false;
    }
};

}  // namespace

QString sourceProblem(const QByteArray& bytes) {
    if (bytes.size() > WorkflowLimits::kBytes) return tr("Split this source into files of at most 256 KiB.");
    if (!bytes.isValidUtf8() || bytes.contains('\0') || bytes.startsWith("\xef\xbb\xbf\xef\xbb\xbf")) {
        return tr("Use UTF-8 text with at most one leading BOM.");
    }
    return {};
}

Syntax dataSyntax(QStringView trimmed) {
    if (trimmed.startsWith(u'[')) return Syntax::Json;
    if (!trimmed.startsWith(u'{')) return Syntax::Yaml;
    static const QRegularExpression flow(QStringLiteral(R"(^\{\s*(?:format|id|name|steps|inputs|jobs|tasks)\s*:\s)"));
    return trimmed.contains(flow) ? Syntax::Yaml : Syntax::Json;
}

Document readData(const QByteArray& bytes, Syntax syntax) {
    const auto issue = sourceProblem(bytes);
    if (!issue.isEmpty()) return {{}, issue};
    const auto data = bytes.startsWith("\xef\xbb\xbf") ? bytes.sliced(3) : bytes;
    if (syntax == Syntax::Auto) syntax = dataSyntax(QString::fromUtf8(data).trimmed());
    return syntax == Syntax::Json ? JsonReader().read(data) : YamlReader().read(data);
}

}  // namespace je::workflow
