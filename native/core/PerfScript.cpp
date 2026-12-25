#include "core/PerfScript.h"

#include <QHash>

#include <climits>
#include <optional>

namespace je {

namespace {

constexpr int kMaxSteps = 10000;
constexpr int kMaxWaitMs = 10 * 60 * 1000;
constexpr int kDefaultBackgroundMs = 60 * 1000;

std::optional<int> number(const QString& text, int low, int high) {
    bool ok = false;
    const int value = text.toInt(&ok);
    return ok && value >= low && value <= high ? std::optional<int>(value) : std::nullopt;
}

// 一行解析成步驟；錯誤時回傳原因 / Parse one line into a step; returns the reason on error.
QString parseLine(const QString& command, const QString& argument, PerfStep& step) {
    using Kind = PerfStep::Kind;
    static const QHash<QString, Kind> kinds{{"openFile", Kind::OpenFile}, {"goto", Kind::Goto}, {"type", Kind::Type}, {"action", Kind::Action},
                                            {"wait", Kind::Wait}, {"waitForBackground", Kind::WaitForBackground}, {"waitForReview", Kind::WaitForReview}};
    const auto kind = kinds.constFind(command);
    if (kind == kinds.cend()) {
        return QStringLiteral("unknown command %%1").arg(command);
    }
    step.kind = *kind;
    const QStringList words = argument.split(u' ', Qt::SkipEmptyParts);
    switch (step.kind) {
    case Kind::OpenFile: {
        const qsizetype space = argument.lastIndexOf(u' ');
        const auto line = space > 0 ? number(argument.mid(space + 1), 1, INT_MAX) : std::nullopt;
        step.text = line ? argument.left(space).trimmed() : argument;
        step.first = line.value_or(0);
        return step.text.isEmpty() ? QStringLiteral("%openFile needs a path") : QString();
    }
    case Kind::Goto: {
        const auto line = number(words.value(0), 1, INT_MAX);
        const auto column = number(words.value(1, QStringLiteral("1")), 1, INT_MAX);
        step.first = line.value_or(0);
        step.second = column.value_or(0);
        return line && column && words.size() <= 2 ? QString() : QStringLiteral("%goto needs a line and a column");
    }
    case Kind::Type:
    case Kind::Action:
        // %type 的 \n 代表 Enter / In %type, \n stands for Enter.
        step.text = step.kind == Kind::Type ? QString(argument).replace(QStringLiteral("\\n"), QStringLiteral("\n")) : argument;
        return argument.isEmpty() ? QStringLiteral("%%1 needs text").arg(command) : QString();
    case Kind::Wait:
    case Kind::WaitForBackground:
    case Kind::WaitForReview: {
        const auto ms = number(words.value(0, QString::number(kDefaultBackgroundMs)), 0, kMaxWaitMs);
        step.first = ms.value_or(0);
        return ms && (step.kind != Kind::Wait || !words.isEmpty()) ? QString()
                                                                               : QStringLiteral("%%1 needs milliseconds up to 600000").arg(command);
    }
    }
    return {};
}

}  // namespace

PerfScript parsePerfScript(const QString& source) {
    PerfScript script;
    const QStringList lines = source.split(u'\n');
    for (qsizetype i = 0; i < lines.size() && script.steps.size() < kMaxSteps; ++i) {
        const QString line = lines.at(i).trimmed();
        if (line.isEmpty() || line.startsWith(u'#')) {
            continue;
        }
        if (!line.startsWith(u'%')) {
            script.errors.append(QStringLiteral("%1: a step starts with %").arg(i + 1));
            continue;
        }
        const qsizetype space = line.indexOf(u' ');
        PerfStep step;
        step.line = static_cast<int>(i + 1);
        const QString error = parseLine(line.mid(1, space < 0 ? -1 : space - 1), space < 0 ? QString() : line.mid(space + 1).trimmed(), step);
        if (error.isEmpty()) {
            script.steps.append(step);
        } else {
            script.errors.append(QStringLiteral("%1: %2").arg(i + 1).arg(error));
        }
    }
    return script;
}

QString describePerfStep(const PerfStep& step) {
    using Kind = PerfStep::Kind;
    switch (step.kind) {
    case Kind::OpenFile: return QStringLiteral("%openFile %1").arg(step.text);
    case Kind::Goto: return QStringLiteral("%goto %1 %2").arg(step.first).arg(step.second);
    case Kind::Type: return QStringLiteral("%type %1").arg(step.text);
    case Kind::Action: return QStringLiteral("%action %1").arg(step.text);
    case Kind::Wait: return QStringLiteral("%wait %1").arg(step.first);
    case Kind::WaitForBackground: return QStringLiteral("%waitForBackground %1").arg(step.first);
    case Kind::WaitForReview: return QStringLiteral("%waitForReview %1").arg(step.first);
    }
    return {};
}

}  // namespace je
