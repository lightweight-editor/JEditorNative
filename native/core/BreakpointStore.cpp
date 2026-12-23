#include "core/BreakpointStore.h"

#include "core/LspTypes.h"

#include <algorithm>

namespace je {

namespace {

constexpr QChar kFieldSeparator = u'\t';
constexpr QChar kLineSeparator = u',';
constexpr QLatin1StringView kFunctionEntry{"()"};

QList<int> sortedUnique(QList<int> lines) {
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    return lines;
}

}  // namespace

int shiftLine(int line, const LineEdit& edit) {
    const int delta = edit.newEndRow - edit.oldEndRow;
    if (line < edit.startRow) {
        return line;
    }
    if (line == edit.startRow) {
        // 在行首插入（例如在這行前面按 Enter）時，原本的文字被推下去，中斷點跟著走
        // Inserting at a line start (Enter before the text, say) pushes the text down; the breakpoint follows.
        const bool pushedDown = edit.pureInsertion && edit.startColumn == 0;
        return pushedDown ? line + delta : line;
    }
    // 位在被取代範圍內的行已經不存在，它的中斷點一併移除
    // A line inside the replaced range no longer exists, and neither does its breakpoint.
    return line > edit.oldEndRow ? line + delta : -1;
}

QList<int> shiftBreakpointLines(const QList<int>& lines, const LineEdit& edit) {
    QList<int> result;
    result.reserve(lines.size());
    for (const int line : lines) {
        if (const int shifted = shiftLine(line, edit); shifted >= 0) {
            result.append(shifted);
        }
    }
    return sortedUnique(result);
}

QStringList encodeBreakpoints(const QHash<QString, QList<int>>& byPath) {
    QStringList entries;
    for (auto it = byPath.cbegin(); it != byPath.cend(); ++it) {
        QStringList numbers;
        for (const int line : it.value()) {
            numbers.append(QString::number(line));
        }
        if (!numbers.isEmpty()) {
            entries.append(numbers.join(kLineSeparator) + kFieldSeparator + it.key());
        }
    }
    entries.sort();
    return entries;
}

QHash<QString, QList<int>> decodeBreakpoints(const QStringList& entries) {
    QHash<QString, QList<int>> byPath;
    for (const QString& entry : entries) {
        const qsizetype tab = entry.indexOf(kFieldSeparator);
        if (tab <= 0) {
            continue;
        }
        QList<int> lines;
        for (const QString& number : entry.left(tab).split(kLineSeparator, Qt::SkipEmptyParts)) {
            bool ok = false;
            const int line = number.toInt(&ok);
            if (ok && line >= 0) {
                lines.append(line);
            }
        }
        const QString path = entry.mid(tab + 1);
        if (!lines.isEmpty() && !path.isEmpty()) {
            byPath.insert(path, sortedUnique(lines));
        }
    }
    return byPath;
}

BreakpointStore::BreakpointStore(QObject* parent) : QObject(parent) {}

QList<int> BreakpointStore::lines(const QString& path) const {
    return lines_.value(pathKey(path));
}

bool BreakpointStore::contains(const QString& path, int line) const {
    return lines_.value(pathKey(path)).contains(line);
}

void BreakpointStore::toggle(const QString& path, int line) {
    QList<int> current = lines(path);
    if (current.contains(line)) {
        current.removeAll(line);
    } else {
        current.append(line);
    }
    setLines(path, current);
}

void BreakpointStore::setLines(const QString& path, QList<int> lines) {
    if (path.isEmpty()) {
        return;
    }
    const QString key = pathKey(path);
    lines = sortedUnique(lines);
    if (lines == lines_.value(key)) {
        return;
    }
    // 拿掉的中斷點連選項一起丟掉 / A removed breakpoint takes its options with it.
    if (options_.contains(key)) {
        QHash<int, BreakpointOptions>& options = options_[key];
        options.removeIf([&lines](const auto& entry) { return !lines.contains(entry.key()); });
        if (options.isEmpty()) {
            options_.remove(key);
        }
    }
    if (lines.isEmpty()) {
        lines_.remove(key);
        originalPaths_.remove(key);
    } else {
        lines_.insert(key, lines);
        originalPaths_.insert(key, path);
    }
    emit changed(path);
}

void BreakpointStore::applyEdit(const QString& path, const LineEdit& edit) {
    const QString key = pathKey(path);
    const QList<int> current = lines_.value(key);
    if (current.isEmpty()) {
        return;
    }
    QHash<int, BreakpointOptions> moved;
    const QHash<int, BreakpointOptions> old = options_.value(key);
    for (auto it = old.cbegin(); it != old.cend(); ++it) {
        if (const int line = shiftLine(it.key(), edit); line >= 0) {
            moved.insert(line, it.value());
        }
    }
    if (moved.isEmpty()) {
        options_.remove(key);
    } else {
        options_.insert(key, moved);
    }
    setLines(path, shiftBreakpointLines(current, edit));
}

BreakpointOptions BreakpointStore::options(const QString& path, int line) const {
    return options_.value(pathKey(path)).value(line);
}

void BreakpointStore::setOptions(const QString& path, int line, const BreakpointOptions& options) {
    const QString key = pathKey(path);
    if (options.isEmpty()) {
        options_[key].remove(line);
        if (options_[key].isEmpty()) {
            options_.remove(key);
        }
    } else {
        options_[key].insert(line, options);
    }
    emit changed(path);
}

void BreakpointStore::setFunction(const QString& name, const BreakpointOptions& options) {
    if (name.isEmpty() || (functions_.contains(name) && functions_.value(name) == options)) {
        return;
    }
    functions_.insert(name, options);
    emit functionsChanged();
}

void BreakpointStore::removeFunction(const QString& name) {
    if (functions_.remove(name) > 0) {
        emit functionsChanged();
    }
}

void BreakpointStore::setMuted(bool muted) {
    if (muted_ == muted) {
        return;
    }
    muted_ = muted;
    emit mutedChanged(muted);
    for (const QString& path : paths()) {
        emit changed(path);
    }
}

QStringList BreakpointStore::paths() const {
    return originalPaths_.values();
}

void BreakpointStore::clear() {
    const QStringList cleared = paths();
    lines_.clear();
    originalPaths_.clear();
    options_.clear();
    for (const QString& path : cleared) {
        emit changed(path);
    }
    if (!functions_.isEmpty()) {
        functions_.clear();
        emit functionsChanged();
    }
}

QStringList BreakpointStore::save() const {
    QHash<QString, QList<int>> byPath;
    for (auto it = lines_.cbegin(); it != lines_.cend(); ++it) {
        byPath.insert(originalPaths_.value(it.key()), it.value());
    }
    QStringList entries = encodeBreakpoints(byPath);
    // 選項另存一筆 "@行<Tab>路徑<Tab>條件<Tab>命中<Tab>訊息"；舊版讀到時會略過
    // Options are saved as "@line<Tab>path<Tab>condition<Tab>hit<Tab>message"; older versions skip them.
    const auto clean = [](QString text) { return text.replace(kFieldSeparator, u' ').replace(u'\n', u' '); };
    for (auto it = options_.cbegin(); it != options_.cend(); ++it) {
        for (auto line = it.value().cbegin(); line != it.value().cend(); ++line) {
            const BreakpointOptions& value = line.value();
            // 第六欄是旗標：d 表示停用；暫時中斷點不存 / The sixth field holds flags: d for disabled; temporary ones are not saved.
            if (value.temporary) {
                continue;
            }
            entries.append(QStringList{u'@' + QString::number(line.key()), originalPaths_.value(it.key()), clean(value.condition),
                                       clean(value.hitCondition), clean(value.logMessage),
                                       value.enabled ? QString() : QStringLiteral("d")}
                               .join(kFieldSeparator));
        }
    }
    // 函式中斷點存成 "()<Tab>名稱<Tab>條件<Tab>命中<Tab>旗標"，舊版同樣會略過
    // Function breakpoints are saved as "()<Tab>name<Tab>condition<Tab>hit<Tab>flags"; older versions skip them too.
    for (auto it = functions_.cbegin(); it != functions_.cend(); ++it) {
        entries.append(QStringList{QString(kFunctionEntry), it.key(), clean(it->condition), clean(it->hitCondition),
                                   it->enabled ? QString() : QStringLiteral("d")}
                           .join(kFieldSeparator));
    }
    return entries;
}

void BreakpointStore::load(const QStringList& entries) {
    clear();
    const QHash<QString, QList<int>> byPath = decodeBreakpoints(entries);
    for (auto it = byPath.cbegin(); it != byPath.cend(); ++it) {
        setLines(it.key(), it.value());
    }
    constexpr qsizetype kOptionFields = 5;
    for (const QString& entry : entries) {
        const QStringList fields = entry.split(kFieldSeparator);
        if (entry.startsWith(u'@') && fields.size() >= kOptionFields && contains(fields[1], fields[0].mid(1).toInt())) {
            BreakpointOptions options{fields[2], fields[3], fields[4]};
            options.enabled = !fields.value(kOptionFields).contains(u'd');
            setOptions(fields[1], fields[0].mid(1).toInt(), options);
        } else if (fields.first() == kFunctionEntry && fields.size() == kOptionFields) {
            BreakpointOptions options{fields[2], fields[3], {}};
            options.enabled = !fields.last().contains(u'd');
            setFunction(fields[1], options);
        }
    }
}

}  // namespace je
