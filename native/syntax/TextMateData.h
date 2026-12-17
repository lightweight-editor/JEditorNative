#pragma once

#include "syntax/TextMate.h"

#include <QJsonObject>

namespace je::textmate {

struct Capture {
    int group;
    TokenStyle style;
};

struct Rule {
    enum class Kind { Group, Include, Match, Region };
    Kind kind = Kind::Group;
    QString reference;
    QRegularExpression start;
    QRegularExpression end;
    QString endTemplate;
    TokenStyle style = TokenStyle::None;
    TokenStyle content = TokenStyle::None;
    QList<Capture> openCaptures;
    QList<Capture> closeCaptures;
    QList<int> patterns;
    bool applyEndLast = false;
};

struct Program {
    QString name;
    QString scope;
    QStringList types;
    QList<Rule> rules;
};

QJsonObject readSource(const QByteArray& source, QString* error);
QRegularExpression compilePattern(const QString& source);
QString expandEnd(const QString& source, const QRegularExpressionMatch& begin);

}  // namespace je::textmate
