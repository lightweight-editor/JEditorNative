#include "core/Snippets.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>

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

}  // namespace

SnippetExpansion expandSnippet(const QString& body, const QString& indent) {
    constexpr int kMaxOccurrences = 128;
    if (body.size() > kMaxSnippetBody || indent.size() > kMaxSnippetBody) {
        return {};
    }
    int count = 0;
    SnippetExpansion result;
    QMap<int, SnippetField> fields;
    QMap<int, QString> defaults;
    for (qsizetype i = 0; i < body.size();) {
        if (result.text.size() > kMaxExpandedSnippet) {
            return {};
        }
        const QChar ch = body[i];
        if (ch == u'\\' && i + 1 < body.size() && body[i + 1] == u'$') {
            result.text += u'$';
            i += 2;
            continue;
        }
        int index = 0;
        QString placeholder;
        const qsizetype end = ch == u'$' ? readField(body, i, &index, &placeholder) : -1;
        if (end < 0) {
            result.text += ch == u'\n' ? u'\n' + indent : QString(ch);
            ++i;
            continue;
        }
        if (++count > kMaxOccurrences) {
            return {};
        }
        // 同編號的欄位共用第一個預設值 / Fields sharing a number share the first default.
        if (!defaults.contains(index) || defaults.value(index).isEmpty()) {
            defaults.insert(index, placeholder);
        }
        const QString value = defaults.value(index);
        fields[index].index = index;
        fields[index].ranges.append({static_cast<int>(result.text.size()), static_cast<int>(result.text.size() + value.size())});
        result.text += value;
        i = end;
    }
    if (result.text.size() > kMaxExpandedSnippet) {
        return {};
    }
    for (auto it = fields.cbegin(); it != fields.cend(); ++it) {
        if (it.key() != 0) {
            result.fields.append(it.value());
        }
    }
    if (fields.contains(0)) {
        result.fields.append(fields.value(0));
    } else {
        result.fields.append({0, {{static_cast<int>(result.text.size()), static_cast<int>(result.text.size())}}});
    }
    return result;
}

QList<Snippet> parseSnippets(const QByteArray& json, const QString& defaultLanguage) {
    QList<Snippet> snippets;
    constexpr int kMaxFileEntries = 1024;
    constexpr int kMaxSnippetDetail = 1024;
    for (const QJsonValue& value : QJsonDocument::fromJson(json).array()) {
        if (snippets.size() >= kMaxFileEntries) {
            break;
        }
        const QJsonObject object = value.toObject();
        Snippet snippet;
        snippet.trigger = object.value("trigger").toString();
        snippet.description = object.value("description").toString().left(kMaxSnippetDetail);
        snippet.language = object.value("language").toString(defaultLanguage);
        const QJsonValue body = object.value("body");
        if (body.isArray()) {
            QStringList lines;
            for (const QJsonValue& line : body.toArray()) {
                if (!line.isString()) {
                    lines.clear();
                    break;
                }
                lines.append(line.toString());
            }
            snippet.body = lines.join(u'\n');
        } else {
            snippet.body = body.toString();
        }
        if (snippet.language.size() <= kMaxSnippetTrigger && !snippet.trigger.isEmpty() && snippet.trigger.size() <= kMaxSnippetTrigger
            && !snippet.body.isEmpty() && snippet.body.size() <= kMaxSnippetBody) {
            snippets.append(snippet);
        }
    }
    return snippets;
}

QList<Snippet> builtInSnippets() {
    const QString python = QStringLiteral("python");
    return {
        {"main", "if __name__ == '__main__'", "if __name__ == \"__main__\":\n    ${1:main()}$0", python},
        {"ifmain", "if __name__ == '__main__'", "if __name__ == \"__main__\":\n    ${1:main()}$0", python},
        {"iter", "Iterate (for ... in ...)", "for ${1:item} in ${2:iterable}:\n    ${3:pass}$0", python},
        {"itar", "Iterate with an index", "for ${1:i} in range(len(${2:items})):\n    ${3:item} = $2[$1]\n    $0", python},
        {"enum", "Iterate with enumerate", "for ${1:i}, ${2:item} in enumerate(${3:items}):\n    $0", python},
        {"def", "Function", "def ${1:name}(${2}):\n    ${3:pass}$0", python},
        {"defs", "Method", "def ${1:name}(self${2}):\n    ${3:pass}$0", python},
        {"cls", "Class", "class ${1:Name}:\n    def __init__(self${2}):\n        ${3:pass}$0", python},
        {"prop", "Property", "@property\ndef ${1:name}(self):\n    return self._$1$0", python},
        {"try", "try / except", "try:\n    ${1:pass}\nexcept ${2:Exception} as ${3:error}:\n    ${4:raise}$0", python},
        {"with", "with statement", "with ${1:expression} as ${2:target}:\n    ${3:pass}$0", python},
        {"compl", "List comprehension", "[${1:item} for $1 in ${2:items}]$0", python},
        {"dataclass", "Dataclass", "@dataclass\nclass ${1:Name}:\n    ${2:field}: ${3:int}$0", python},
    };
}

QList<Snippet> snippetsFor(const QList<Snippet>& all, const QString& languageId) {
    QList<Snippet> result;
    for (const Snippet& snippet : all) {
        if (snippet.language.isEmpty() || snippet.language == languageId) {
            result.append(snippet);
        }
    }
    return result;
}

}  // namespace je
