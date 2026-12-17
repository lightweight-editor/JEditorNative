#include "core/Snippets.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace je {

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

QList<Snippet> builtInSurroundSnippets() {
    const QString python = QStringLiteral("python");
    const QString markdown = QStringLiteral("markdown");
    return {
        {"if", "if …", "if ${1:condition}:\n$INDENT$$SELECTION$$0", python},
        {"ifelse", "if … else", "if ${1:condition}:\n$INDENT$$SELECTION$\nelse:\n$INDENT$${2:pass}$0", python},
        {"for", "for … in …", "for ${1:item} in ${2:items}:\n$INDENT$$SELECTION$$0", python},
        {"while", "while …", "while ${1:condition}:\n$INDENT$$SELECTION$$0", python},
        {"with", "with … as …", "with ${1:expression} as ${2:target}:\n$INDENT$$SELECTION$$0", python},
        {"try", "try … except", "try:\n$INDENT$$SELECTION$\nexcept ${1:Exception} as ${2:error}:\n$INDENT$${3:raise}$0", python},
        {"tryfinally", "try … finally", "try:\n$INDENT$$SELECTION$\nfinally:\n$INDENT$${1:pass}$0", python},
        {"def", "def …", "def ${1:name}(${2}):\n$INDENT$$SELECTION$$0", python},
        {"print", "print(…)", "print($SELECTION$)$0", python},
        {"tag", "<div>…</div>", "<${1:div}>$SELECTION$</$1>$0", "html"},
        {"tag", "<tag>…</tag>", "<${1:tag}>$SELECTION$</$1>$0", "xml"},
        {"link", "<a href=\"…\">…</a>", "<a href=\"${1:url}\">$SELECTION$</a>$0", "html"},
        {"bold", "**…**", "**$SELECTION$**$0", markdown},
        {"italic", "*…*", "*$SELECTION$*$0", markdown},
        {"code", "`…`", "`$SELECTION$`$0", markdown},
        {"fence", "``` … ```", "```${1:python}\n$SELECTION$\n```$0", markdown},
        {"link", "[…](…)", "[$SELECTION$](${1:url})$0", markdown},
        {"parens", "(…)", "($SELECTION$)$0", {}},
        {"brackets", "[…]", "[$SELECTION$]$0", {}},
        {"braces", "{…}", "{$SELECTION$}$0", {}},
        {"quotes", "\"…\"", "\"$SELECTION$\"$0", {}},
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
