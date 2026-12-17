#include "core/InlayHints.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

#include <algorithm>

namespace je {

namespace {

QString labelText(const QJsonValue& label) {
    if (label.isString()) {
        return label.toString();
    }
    QString text;
    for (const QJsonValue& part : label.toArray()) {
        text += part.toObject().value("value").toString();
    }
    return text;
}

}  // namespace

QList<InlayHint> parseInlayHints(const QJsonValue& result) {
    QList<InlayHint> hints;
    for (const QJsonValue& value : result.toArray()) {
        const QJsonObject object = value.toObject();
        InlayHint hint;
        hint.position = parsePosition(object.value("position"));
        hint.label = labelText(object.value("label")).trimmed();
        const int kind = object.value("kind").toInt();
        hint.kind = kind == 1 ? InlayHint::Kind::Type : kind == 2 ? InlayHint::Kind::Parameter : InlayHint::Kind::Other;
        hint.paddingLeft = object.value("paddingLeft").toBool();
        hint.paddingRight = object.value("paddingRight").toBool();
        if (!hint.label.isEmpty()) {
            hints.append(hint);
        }
    }
    return hints;
}

QString inlayLineText(QList<InlayHint> hints, bool showTypes, bool showParameters) {
    std::stable_sort(hints.begin(), hints.end(), [](const InlayHint& left, const InlayHint& right) {
        return left.position.character < right.position.character;
    });
    QStringList parts;
    for (const InlayHint& hint : std::as_const(hints)) {
        const bool wanted = hint.kind == InlayHint::Kind::Parameter ? showParameters : showTypes;
        if (wanted) {
            parts.append(hint.label);
        }
    }
    return parts.join(QStringLiteral("  "));
}

}  // namespace je
