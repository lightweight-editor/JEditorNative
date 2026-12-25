#include "core/LspFeatures.h"

#include "core/FileIndex.h"

#include <QDir>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace je {

namespace {

// 縮排推算時一個 Tab 算幾格 / How many columns a tab counts for when inferring indentation.
constexpr int kTabColumns = 4;

QString documentationText(const QJsonValue& value) {
    // MarkupContent 或純字串 / MarkupContent or a plain string.
    return value.isObject() ? value.toObject().value("value").toString() : value.toString();
}

QList<std::pair<int, int>> parameterSpans(const QString& label, const QJsonArray& parameters) {
    QList<std::pair<int, int>> spans;
    int searchFrom = static_cast<int>(label.indexOf(u'(')) + 1;
    for (const QJsonValue& value : parameters) {
        const QJsonValue parameterLabel = value.toObject().value("label");
        if (parameterLabel.isArray()) {
            // 伺服器給的位移不一定落在簽名之內；超出範圍時視為沒有位置，介面才不會切錯字串。
            // Server offsets may fall outside the label; treat them as absent so callers never slice wrongly.
            const QJsonArray offsets = parameterLabel.toArray();
            const int start = offsets.at(0).toInt(-1);
            const int end = offsets.at(1).toInt(-1);
            const bool inside = start >= 0 && start <= end && end <= label.size();
            spans.append(inside ? std::pair{start, end} : std::pair{0, 0});
            continue;
        }
        // 字串形式的參數名：在簽名裡依序往後找 / A string label: search forward through the signature.
        const QString text = parameterLabel.toString();
        const int at = static_cast<int>(label.indexOf(text, std::max(0, searchFrom)));
        if (at < 0) {
            spans.append({0, 0});
            continue;
        }
        spans.append({at, at + static_cast<int>(text.size())});
        searchFrom = at + static_cast<int>(text.size());
    }
    return spans;
}

}  // namespace

CodeActionEntry parseCodeAction(const QJsonObject& object) {
    CodeActionEntry entry;
    entry.raw = object;
    entry.title = object.value("title").toString();
    // 舊式的 Command：command 欄位本身是字串 / A bare Command: its command field is a string.
    if (object.value("command").isString()) {
        entry.command = object;
        return entry;
    }
    entry.kind = object.value("kind").toString();
    entry.preferred = object.value("isPreferred").toBool();
    if (object.contains("edit")) {
        entry.hasEdit = true;
        entry.edit = parseWorkspaceEdit(object.value("edit"));
    }
    entry.command = object.value("command").toObject();
    return entry;
}

QList<CodeActionEntry> parseCodeActions(const QJsonValue& result) {
    QList<CodeActionEntry> entries;
    for (const QJsonValue& value : result.toArray()) {
        const QJsonObject object = value.toObject();
        if (object.contains("disabled") || object.value("title").toString().isEmpty()) {
            continue;
        }
        entries.append(parseCodeAction(object));
    }
    std::stable_sort(entries.begin(), entries.end(),
                     [](const CodeActionEntry& left, const CodeActionEntry& right) { return left.preferred && !right.preferred; });
    return entries;
}

SignatureHelpResult parseSignatureHelp(const QJsonValue& result) {
    SignatureHelpResult help;
    const QJsonObject object = result.toObject();
    const int globalActive = object.value("activeParameter").toInt(0);
    for (const QJsonValue& value : object.value("signatures").toArray()) {
        const QJsonObject signature = value.toObject();
        SignatureInfo info;
        info.label = signature.value("label").toString();
        info.documentation = documentationText(signature.value("documentation"));
        info.parameters = parameterSpans(info.label, signature.value("parameters").toArray());
        info.activeParameter = signature.value("activeParameter").toInt(globalActive);
        help.signatures.append(info);
    }
    help.activeSignature = std::clamp(object.value("activeSignature").toInt(0), 0,
                                      std::max(0, static_cast<int>(help.signatures.size()) - 1));
    return help;
}

QList<FoldRange> parseFoldingRanges(const QJsonValue& result) {
    QList<FoldRange> ranges;
    for (const QJsonValue& value : result.toArray()) {
        const QJsonObject object = value.toObject();
        ranges.append({object.value("startLine").toInt(), object.value("endLine").toInt()});
    }
    return normalizeFoldRanges(ranges);
}

QList<FoldRange> indentationFoldRanges(const QString& text) {
    const QStringList lines = text.split(u'\n');
    const auto indentOf = [](const QString& line) {
        int indent = 0;
        for (const QChar ch : line) {
            if (ch == u' ') {
                ++indent;
            } else if (ch == u'\t') {
                indent += kTabColumns;
            } else {
                break;
            }
        }
        return indent;
    };
    QList<FoldRange> ranges;
    // 堆疊放 (縮排, 起始行)：遇到縮排較淺的行就把比它深的區塊收尾
    // The stack holds (indent, start line): a shallower line closes every deeper block.
    QList<std::pair<int, int>> stack;
    int lastContent = -1;
    for (int i = 0; i <= lines.size(); ++i) {
        const bool atEnd = i == lines.size();
        if (!atEnd && lines[i].trimmed().isEmpty()) {
            continue;
        }
        const int indent = atEnd ? -1 : indentOf(lines[i]);
        while (!stack.isEmpty() && stack.last().first >= indent) {
            ranges.append({stack.last().second, lastContent});
            stack.removeLast();
        }
        if (!atEnd) {
            if (lastContent >= 0 && indent > indentOf(lines[lastContent])) {
                stack.append({indentOf(lines[lastContent]), lastContent});
            }
            lastContent = i;
        }
    }
    return normalizeFoldRanges(ranges);
}

QList<NamedRegion> customRegions(const QString& text) {
    static const QRegularExpression start(QStringLiteral(R"re(^\s*(?:#|//|--|<!--)\s*region\b\s*(.*?)\s*(?:-->)?\s*$)re"));
    static const QRegularExpression end(QStringLiteral(R"re(^\s*(?:#|//|--|<!--)\s*endregion\b)re"));
    QList<NamedRegion> regions;
    QList<std::pair<int, QString>> open;
    const QStringList lines = text.split(u'\n');
    for (int line = 0; line < lines.size(); ++line) {
        if (const QRegularExpressionMatch match = start.match(lines[line]); match.hasMatch()) {
            open.append({line, match.captured(1)});
        } else if (end.match(lines[line]).hasMatch() && !open.isEmpty()) {
            const auto [first, name] = open.takeLast();
            regions.append({{first, line}, name});
        }
    }
    std::sort(regions.begin(), regions.end(),
              [](const NamedRegion& left, const NamedRegion& right) { return left.range.startLine < right.range.startLine; });
    return regions;
}

QList<FoldRange> normalizeFoldRanges(QList<FoldRange> ranges) {
    ranges.removeIf([](const FoldRange& range) { return range.endLine <= range.startLine; });
    std::sort(ranges.begin(), ranges.end(), [](const FoldRange& left, const FoldRange& right) {
        return left.startLine != right.startLine ? left.startLine < right.startLine : left.endLine > right.endLine;
    });
    QList<FoldRange> unique;
    for (const FoldRange& range : ranges) {
        if (unique.isEmpty() || unique.last().startLine != range.startLine) {
            unique.append(range);
        }
    }
    return unique;
}

QJsonObject toJson(const Diagnostic& diagnostic) {
    QJsonObject object{{"range", toJson(diagnostic.range)},
                       {"severity", static_cast<int>(diagnostic.severity)},
                       {"message", diagnostic.message}};
    if (!diagnostic.source.isEmpty()) {
        object.insert("source", diagnostic.source);
    }
    if (!diagnostic.code.isEmpty()) {
        object.insert("code", diagnostic.code);
    }
    return object;
}

QJsonArray fileEvents(const QString& root, const ProjectChanges& changes) {
    // LSP 的 FileChangeType / LSP's FileChangeType.
    enum { Created = 1, Changed = 2, Deleted = 3 };
    QJsonArray events;
    const QDir folder(root);
    const auto append = [&events, &folder](const QStringList& files, int type) {
        for (const QString& file : files) {
            events.append(QJsonObject{{"uri", pathToUri(QDir::cleanPath(folder.absoluteFilePath(file)))}, {"type", type}});
        }
    };
    append(changes.created, Created);
    append(changes.changed, Changed);
    append(changes.deleted, Deleted);
    return events;
}

}  // namespace je
