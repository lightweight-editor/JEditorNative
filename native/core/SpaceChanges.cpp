#include "core/SpaceChanges.h"

#include <QFileInfo>
#include <QSet>

#include <algorithm>

namespace je {

namespace {

// 一處修改裡的比對上限；超過就照原本的順序並排 / The limit for comparing within one change. Beyond it the lines are paired in order.
constexpr int kMaxDifferences = 512;

QString withoutSpace(QString text) {
    text.removeIf([](QChar c) { return c.isSpace(); });
    return text;
}

qsizetype indentation(const QString& line) {
    return std::find_if(line.cbegin(), line.cend(), [](QChar c) { return !c.isSpace(); }) - line.cbegin();
}

QStringList textLines(const QStringList& lines, int start, int count) {
    QStringList result = lines.mid(start, count);
    result.removeIf([](const QString& line) { return line.trimmed().isEmpty(); });
    return result;
}

/// 把一處修改的行兩兩並排；行號是整個檔案的 / Pairs the lines of one change, numbered as in the whole file.
void pairInOrder(const TextComparison& texts, const DiffHunk& part, QList<SideBySideRow>& rows) {
    for (int row = 0; row < std::max(part.baseCount, part.currentCount); ++row) {
        const bool hasLeft = row < part.baseCount;
        const bool hasRight = row < part.currentCount;
        rows.append({hasLeft ? texts.left.at(part.baseStart + row) : QString(), hasRight ? texts.right.at(part.currentStart + row) : QString(),
                     hasLeft ? part.baseStart + row : -1, hasRight ? part.currentStart + row : -1,
                     hasLeft && hasRight ? SideBySideRow::Kind::Changed : hasLeft ? SideBySideRow::Kind::Removed : SideBySideRow::Kind::Added});
    }
}

void pairAcrossSpace(const TextComparison& texts, const DiffHunk& hunk, SpaceMeaning meaning, QList<SideBySideRow>& rows) {
    QStringList left;
    QStringList right;
    for (int i = 0; i < hunk.baseCount; ++i) {
        left.append(withoutSpace(texts.left.at(hunk.baseStart + i)));
    }
    for (int i = 0; i < hunk.currentCount; ++i) {
        right.append(withoutSpace(texts.right.at(hunk.currentStart + i)));
    }
    QList<DiffHunk> parts = diffHunks(left, right, kMaxDifferences);
    if (parts.isEmpty() && left != right) {
        pairInOrder(texts, hunk, rows);
        return;
    }
    parts.append({hunk.baseCount, 0, hunk.currentCount, 0});
    int from = 0;
    int to = 0;
    for (const DiffHunk& part : std::as_const(parts)) {
        for (; from < part.baseStart; ++from, ++to) {
            const QString& before = texts.left.at(hunk.baseStart + from);
            const QString& after = texts.right.at(hunk.currentStart + to);
            const auto kind = before == after ? SideBySideRow::Kind::Same : sameButSpace(before, after, meaning) ? SideBySideRow::Kind::Space : SideBySideRow::Kind::Changed;
            rows.append({before, after, hunk.baseStart + from, hunk.currentStart + to, kind});
        }
        pairInOrder(texts, {hunk.baseStart + part.baseStart, part.baseCount, hunk.currentStart + part.currentStart, part.currentCount}, rows);
        from += part.baseCount;
        to += part.currentCount;
    }
}

}  // namespace

SpaceMeaning spaceMeaning(const QString& path) {
    static const QSet<QString> layout{"c", "h", "cc", "cpp", "cxx", "hh", "hpp", "hxx", "inl", "m", "mm", "cs", "java", "kt", "kts", "scala", "go", "rs", "swift", "dart",
                                      "js", "jsx", "mjs", "cjs", "ts", "tsx", "mts", "cts", "css", "scss", "less", "php", "json", "json5", "jsonc", "html", "htm", "xml",
                                      "vue", "svelte", "qml", "sql", "toml", "ui", "qrc", "svg", "proto", "glsl", "hlsl", "zig", "lua"};
    static const QSet<QString> everything{"md", "markdown", "mdx", "rst", "txt", "yaml", "yml", "csv", "tsv", "diff", "patch", "snap", "adoc", "org", "tex", "ipynb"};
    const QString suffix = QFileInfo(path).suffix().toLower();
    return layout.contains(suffix) ? SpaceMeaning::None : everything.contains(suffix) ? SpaceMeaning::Everything : SpaceMeaning::Indentation;
}

bool sameButSpace(const QString& before, const QString& after, SpaceMeaning meaning) {
    if (before == after) {
        return true;
    }
    if (meaning == SpaceMeaning::Everything) {
        return false;
    }
    const QString oldText = before.trimmed();
    const QString newText = after.trimmed();
    if (meaning == SpaceMeaning::Indentation && !oldText.isEmpty() && QStringView(before).left(indentation(before)) != QStringView(after).left(indentation(after))) {
        return false;
    }
    if (oldText == newText) {
        return true;
    }
    const auto quoted = [](const QString& text) { return text.contains(u'"') || text.contains(u'\'') || text.contains(u'`'); };
    return !quoted(oldText) && !quoted(newText) && oldText.simplified() == newText.simplified();
}

bool isSpaceOnly(const QStringList& before, const QStringList& after, const DiffHunk& hunk, SpaceMeaning meaning) {
    if (meaning == SpaceMeaning::Everything) {
        return false;
    }
    const QStringList left = textLines(before, hunk.baseStart, hunk.baseCount);
    const QStringList right = textLines(after, hunk.currentStart, hunk.currentCount);
    return left.size() == right.size() && std::equal(left.cbegin(), left.cend(), right.cbegin(), [meaning](const QString& a, const QString& b) { return sameButSpace(a, b, meaning); });
}

AlignedText alignTexts(const TextComparison& comparison, std::optional<SpaceMeaning> ignoreSpace) {
    AlignedText result;
    int left = 0;
    int right = 0;
    const auto addSame = [&](int until) {
        for (; left < until; ++left, ++right) {
            result.rows.append({comparison.left.at(left), comparison.right.at(right), left, right, SideBySideRow::Kind::Same});
        }
    };
    for (const DiffHunk& hunk : comparison.hunks) {
        addSame(hunk.baseStart);
        const int first = static_cast<int>(result.rows.size());
        // 整段都算一處時沒有比對過，在裡面再比也太慢 / When everything is one change nothing was compared, and comparing within it is as slow.
        if (ignoreSpace && !comparison.coarse) {
            pairAcrossSpace(comparison, hunk, *ignoreSpace, result.rows);
        } else {
            pairInOrder(comparison, hunk, result.rows);
        }
        const int height = static_cast<int>(result.rows.size()) - first;
        result.hunks.append({first, height, first, height});
        left += hunk.baseCount;
        right += hunk.currentCount;
    }
    addSame(static_cast<int>(comparison.left.size()));
    return result;
}

}  // namespace je
