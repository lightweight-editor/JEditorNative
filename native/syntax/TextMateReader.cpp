#include "syntax/TextMateData.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QXmlStreamReader>

namespace je::textmate {
namespace {

constexpr int kMaxPlistDepth = 48;
constexpr int kMaxPlistValues = 50000;

class PlistReader final {
public:
    explicit PlistReader(const QByteArray& source) : xml_(source) {}

    QJsonObject read(QString* error) {
        QJsonObject grammar;
        while (!xml_.atEnd()) {
            const auto token = xml_.readNext();
            if (token == QXmlStreamReader::DTD && !xml_.entityDeclarations().isEmpty()) {
                xml_.raiseError(QStringLiteral("XML entities are not supported"));
            }
            if (!xml_.isStartElement()) {
                continue;
            }
            if (xml_.name() != u"plist" || !xml_.readNextStartElement() || xml_.name() != u"dict") {
                xml_.raiseError(QStringLiteral("expected a plist dictionary"));
                break;
            }
            grammar = value(0).toObject();
            if (!xml_.hasError() && xml_.readNextStartElement()) {
                xml_.raiseError(QStringLiteral("multiple plist values"));
            }
        }
        if (xml_.hasError()) {
            if (error) {
                *error = xml_.errorString();
            }
            return {};
        }
        return grammar;
    }

private:
    QJsonValue value(int depth) {
        if (depth > kMaxPlistDepth || ++values_ > kMaxPlistValues) {
            xml_.raiseError(QStringLiteral("plist limits exceeded"));
            return {};
        }
        if (xml_.name() == u"dict") {
            QJsonObject items;
            while (xml_.readNextStartElement()) {
                if (xml_.name() != u"key") {
                    xml_.raiseError(QStringLiteral("expected a key"));
                    return {};
                }
                const auto key = xml_.readElementText();
                if (!xml_.readNextStartElement()) {
                    xml_.raiseError(QStringLiteral("missing value"));
                    return {};
                }
                items.insert(key, value(depth + 1));
            }
            return items;
        }
        if (xml_.name() == u"array") {
            QJsonArray items;
            while (xml_.readNextStartElement()) {
                items.append(value(depth + 1));
            }
            return items;
        }
        if (xml_.name() == u"true" || xml_.name() == u"false") {
            const bool enabled = xml_.name() == u"true";
            xml_.skipCurrentElement();
            return enabled;
        }
        return xml_.readElementText();
    }

    QXmlStreamReader xml_;
    int values_ = 0;
};

}  // namespace

QJsonObject readSource(const QByteArray& source, QString* error) {
    if (source.isEmpty() || source.size() > kMaxTextMateBytes) {
        if (error) {
            *error = QStringLiteral("empty or oversized grammar");
        }
        return {};
    }
    if (source.trimmed().startsWith('<') || source.startsWith("\xef\xbb\xbf<")) {
        return PlistReader(source).read(error);
    }
    QJsonParseError issue;
    const auto document = QJsonDocument::fromJson(source, &issue);
    if (!document.isObject() && error) {
        *error = issue.errorString();
    }
    return document.object();
}

}  // namespace je::textmate
