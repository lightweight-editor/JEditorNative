#include "core/RunAnything.h"

#include "core/FuzzyMatch.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace je {

namespace {

using Suggestion = RunAnythingSuggestion;

// py 啟動器的版本選擇（-3、-3.12、-3.12-64）不是直譯器選項 / The py launcher's version selectors are not interpreter options.
bool isVersionSelector(const QString& token) {
    static const QRegularExpression selector(QStringLiteral("^-\\d+(\\.\\d+)?(-(32|64))?$"));
    return selector.match(token).hasMatch();
}

bool isPythonName(const QString& lower) {
    static const QRegularExpression name(QStringLiteral("^(python(\\d+(\\.\\d+)?)?|py)(\\.exe)?$"));
    return name.match(lower).hasMatch();
}

bool isPythonFile(const QString& token) {
    return token.endsWith(QStringLiteral(".py"), Qt::CaseInsensitive) || token.endsWith(QStringLiteral(".pyw"), Qt::CaseInsensitive);
}

RunAnythingCommand pythonCommand(const QString& line, RunConfig::Kind kind, const QString& target, const QStringList& options,
                                 const QStringList& rest) {
    RunAnythingCommand command;
    command.kind = RunAnythingCommand::Kind::Python;
    command.config.name = line;
    command.config.kind = kind;
    command.config.interpreterOptions = joinCommandLine(options);
    QStringList parameters = rest;
    // pytest 的第一個路徑當成目標，Tests 視窗才有名字可顯示 / pytest's first path becomes the target the Tests window shows.
    if (kind == RunConfig::Kind::Pytest && target.isEmpty() && !rest.isEmpty() && !rest.first().startsWith(u'-')) {
        command.config.target = parameters.takeFirst();
    } else {
        command.config.target = target;
    }
    command.config.parameters = joinCommandLine(parameters);
    return command;
}

RunAnythingCommand interpreterCommand(const QStringList& arguments) {
    RunAnythingCommand command;
    command.kind = RunAnythingCommand::Kind::Interpreter;
    command.arguments = arguments;
    return command;
}

RunAnythingCommand moduleCommand(const QString& line, const QString& module, const QStringList& options, const QStringList& rest) {
    const bool pytest = module == QStringLiteral("pytest");
    return pythonCommand(line, pytest ? RunConfig::Kind::Pytest : RunConfig::Kind::Module, pytest ? QString() : module,
                         options, rest);
}

// python 之後：直譯器選項、-m 模組、-c 程式碼，或腳本加參數 / After python: options, -m module, -c code, or a script.
RunAnythingCommand parsePython(const QString& line, const QStringList& arguments) {
    QStringList options;
    for (qsizetype i = 0; i < arguments.size(); ++i) {
        const QString& argument = arguments.at(i);
        if (argument == QStringLiteral("-m")) {
            return i + 1 < arguments.size() ? moduleCommand(line, arguments.at(i + 1), options, arguments.mid(i + 2))
                                            : interpreterCommand(arguments);
        }
        if (argument.startsWith(QStringLiteral("-m"))) {
            return moduleCommand(line, argument.mid(2), options, arguments.mid(i + 1));
        }
        if (argument == QStringLiteral("-") || argument.startsWith(QStringLiteral("-c"))) {
            return interpreterCommand(arguments);
        }
        if (argument == QStringLiteral("-X") || argument == QStringLiteral("-W")) {
            options << argument;
            if (i + 1 < arguments.size()) {
                options << arguments.at(++i);
            }
            continue;
        }
        if (argument.startsWith(u'-')) {
            options << argument;
            continue;
        }
        return pythonCommand(line, RunConfig::Kind::Script, argument, options, arguments.mid(i + 1));
    }
    return interpreterCommand(arguments);
}

QString leftTrimmed(const QString& text) {
    qsizetype start = 0;
    while (start < text.size() && text.at(start).isSpace()) {
        ++start;
    }
    return text.mid(start);
}

// 依文字去掉重複並限制筆數；設定名稱和指令分開比，名為 pytest 的設定不會吃掉 pytest 指令。
// Deduplicates by text and caps the count; configuration names and commands are compared apart, so a
// configuration named pytest never hides the pytest command.
class SuggestionList {
public:
    explicit SuggestionList(int limit) : limit_(limit) {}

    bool full() const { return items_.size() >= limit_; }

    void add(Suggestion::Kind kind, const QString& text, const QString& detail = {}) {
        const QString key = (kind == Suggestion::Kind::Configuration ? QStringLiteral("c:") : QStringLiteral("x:")) + text;
        if (full() || text.trimmed().isEmpty() || seen_.contains(key)) {
            return;
        }
        seen_.insert(key);
        items_.append({kind, text, detail});
    }

    QList<Suggestion> take() { return std::move(items_); }

private:
    qsizetype limit_;
    QSet<QString> seen_;
    QList<Suggestion> items_;
};

struct Template {
    const char* text;
    Suggestion::Kind kind;
};

// 結尾有空白的只補進輸入框，等使用者打參數 / Those ending in a space only fill the input and wait for an argument.
constexpr Template kTemplates[] = {
    {"python ", Suggestion::Kind::Template},      {"python -m ", Suggestion::Kind::Template},
    {"pytest", Suggestion::Kind::Test},           {"pip install ", Suggestion::Kind::Template},
    {"uv add ", Suggestion::Kind::Template},      {"npm run ", Suggestion::Kind::Template},
};

void addTemplates(SuggestionList& list, const QString& prefix, bool npm) {
    for (const Template& entry : kTemplates) {
        const QString text = QString::fromLatin1(entry.text);
        if ((npm || !text.startsWith(QStringLiteral("npm"))) && text.startsWith(prefix, Qt::CaseInsensitive)) {
            list.add(entry.kind, text);
        }
    }
}

void addRanked(SuggestionList& list, Suggestion::Kind kind, const QString& prefix, const QString& pattern,
               const QStringList& candidates, int limit) {
    for (const int index : fuzzyRank(pattern, candidates, limit)) {
        list.add(kind, prefix + joinCommandLine({candidates.at(index)}));
    }
}

// 測試檔（test_*.py、*_test.py）與放它們的資料夾 / Test files (test_*.py, *_test.py) and the folders holding them.
QStringList testTargets(const QStringList& pythonFiles) {
    QStringList files;
    QStringList folders;
    QSet<QString> seen;
    for (const QString& path : pythonFiles) {
        const QString name = path.section(u'/', -1);
        if (!name.startsWith(QStringLiteral("test_")) && !name.endsWith(QStringLiteral("_test.py"))) {
            continue;
        }
        files.append(path);
        const qsizetype slash = path.lastIndexOf(u'/');
        if (slash > 0 && !seen.contains(path.left(slash))) {
            seen.insert(path.left(slash));
            folders.append(path.left(slash));
        }
    }
    return folders + files;
}

struct Completion {
    QStringList prefixes;
    Suggestion::Kind kind;
};

// 「python 」「pytest 」等開頭後還沒有參數時，補完它的第一個參數。
// After a prefix such as "python " or "pytest ", complete its first argument while it is still one word.
void addCompletions(SuggestionList& list, const QString& typed, const RunAnythingInputs& inputs, int limit) {
    const QList<Completion> completions = {
        {{QStringLiteral("python -m "), QStringLiteral("python3 -m "), QStringLiteral("py -m ")}, Suggestion::Kind::Module},
        {{QStringLiteral("python "), QStringLiteral("python3 "), QStringLiteral("py ")}, Suggestion::Kind::File},
        {{QStringLiteral("pytest "), QStringLiteral("py.test ")}, Suggestion::Kind::Test},
        {{QStringLiteral("npm run ")}, Suggestion::Kind::NpmScript},
    };
    for (const Completion& completion : completions) {
        for (const QString& prefix : completion.prefixes) {
            if (!typed.startsWith(prefix, Qt::CaseInsensitive)) {
                continue;
            }
            const QString argument = typed.mid(prefix.size());
            if (argument.contains(u' ') || (completion.kind == Suggestion::Kind::File && argument.startsWith(u'-'))) {
                return;
            }
            const QString written = typed.left(prefix.size());
            switch (completion.kind) {
            case Suggestion::Kind::Module:
                addRanked(list, completion.kind, written, argument, pythonModules(inputs.pythonFiles), limit);
                break;
            case Suggestion::Kind::File:
                addRanked(list, completion.kind, written, argument, inputs.pythonFiles, limit);
                break;
            case Suggestion::Kind::Test:
                addRanked(list, completion.kind, written, argument, testTargets(inputs.pythonFiles), limit);
                break;
            default:
                addRanked(list, completion.kind, written, argument, inputs.npmScripts, limit);
                break;
            }
            return;
        }
    }
    if (!typed.contains(u' ')) {
        addTemplates(list, typed, !inputs.npmScripts.isEmpty());
        // 單獨的檔名：<file.py> 直接以專案直譯器執行 / A bare file name: <file.py> runs with the project interpreter.
        addRanked(list, Suggestion::Kind::File, {}, typed, inputs.pythonFiles, limit);
    }
}

void addEverything(SuggestionList& list, const RunAnythingInputs& inputs) {
    for (const QString& recent : inputs.recents) {
        list.add(Suggestion::Kind::Recent, recent);
    }
    for (const auto& [name, kind] : inputs.configurations) {
        list.add(Suggestion::Kind::Configuration, name, kind);
    }
    addTemplates(list, {}, !inputs.npmScripts.isEmpty());
}

}  // namespace

RunAnythingCommand parseRunAnything(const QString& line) {
    const QString trimmed = line.trimmed();
    QStringList tokens = QProcess::splitCommand(trimmed);
    if (tokens.isEmpty()) {
        return {};
    }
    const QString first = tokens.takeFirst();
    const QString lower = first.toLower();
    if (isPythonName(lower)) {
        if (lower.startsWith(QStringLiteral("py")) && !lower.startsWith(QStringLiteral("python"))) {
            while (!tokens.isEmpty() && isVersionSelector(tokens.first())) {
                tokens.removeFirst();
            }
        }
        return parsePython(trimmed, tokens);
    }
    if (lower == QStringLiteral("pip") || lower == QStringLiteral("pip3")) {
        return pythonCommand(trimmed, RunConfig::Kind::Module, QStringLiteral("pip"), {}, tokens);
    }
    if (lower == QStringLiteral("pytest") || lower == QStringLiteral("py.test")) {
        return pythonCommand(trimmed, RunConfig::Kind::Pytest, {}, {}, tokens);
    }
    if (isPythonFile(first)) {
        return pythonCommand(trimmed, RunConfig::Kind::Script, first, {}, tokens);
    }
    RunAnythingCommand command;
    command.kind = RunAnythingCommand::Kind::External;
    command.program = first;
    command.arguments = tokens;
    return command;
}

QString joinCommandLine(const QStringList& arguments) {
    QStringList quoted;
    quoted.reserve(arguments.size());
    for (const QString& argument : arguments) {
        const bool plain = !argument.isEmpty()
                           && std::none_of(argument.cbegin(), argument.cend(), [](QChar c) { return c.isSpace() || c == u'"'; });
        if (plain) {
            quoted.append(argument);
        } else {
            // splitCommand 把引號內連續三個 " 當成一個字面的 " / splitCommand reads three quotes inside quotes as one literal quote.
            QString escaped = argument;
            escaped.replace(QStringLiteral("\""), QStringLiteral("\"\"\""));
            quoted.append(u'"' + escaped + u'"');
        }
    }
    return quoted.join(u' ');
}

QList<RunAnythingSuggestion> runAnythingSuggestions(const QString& query, const RunAnythingInputs& inputs, int limit) {
    SuggestionList list(limit);
    const QString typed = leftTrimmed(query);
    if (typed.isEmpty()) {
        addEverything(list, inputs);
        return list.take();
    }
    const QString needle = typed.trimmed();
    // 名稱完全相同的設定排第一 / A configuration named exactly as typed comes first.
    for (const bool exact : {true, false}) {
        for (const auto& [name, kind] : inputs.configurations) {
            if ((name.compare(needle, Qt::CaseInsensitive) == 0) == exact && name.contains(needle, Qt::CaseInsensitive)) {
                list.add(Suggestion::Kind::Configuration, name, kind);
            }
        }
    }
    for (const QString& recent : inputs.recents) {
        if (recent.contains(needle, Qt::CaseInsensitive)) {
            list.add(Suggestion::Kind::Recent, recent);
        }
    }
    addCompletions(list, typed, inputs, limit);
    list.add(Suggestion::Kind::Command, needle);
    return list.take();
}

QStringList pushRunAnythingRecent(QStringList recents, const QString& command, int limit) {
    const QString trimmed = command.trimmed();
    if (trimmed.isEmpty()) {
        return recents;
    }
    recents.removeAll(trimmed);
    recents.prepend(trimmed);
    while (recents.size() > std::max(0, limit)) {
        recents.removeLast();
    }
    return recents;
}

QStringList pythonModules(const QStringList& pythonFiles) {
    static const QRegularExpression identifier(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    QStringList modules;
    QSet<QString> seen;
    for (const QString& path : pythonFiles) {
        if (!path.endsWith(QStringLiteral(".py"))) {
            continue;
        }
        QStringList parts = path.chopped(3).split(u'/', Qt::SkipEmptyParts);
        if (parts.isEmpty() || parts.last() == QStringLiteral("__init__")) {
            continue;
        }
        if (parts.last() == QStringLiteral("__main__")) {
            parts.removeLast();
        }
        const bool valid = !parts.isEmpty() && std::all_of(parts.cbegin(), parts.cend(), [](const QString& part) {
            return identifier.match(part).hasMatch();
        });
        const QString module = parts.join(u'.');
        if (valid && !seen.contains(module)) {
            seen.insert(module);
            modules.append(module);
        }
    }
    return modules;
}

QStringList npmScriptNames(const QByteArray& packageJson) {
    return QJsonDocument::fromJson(packageJson).object().value(QStringLiteral("scripts")).toObject().keys();
}

bool DoubleTapDetector::within(quint64 from, quint64 to) const {
    return to >= from && to - from <= static_cast<quint64>(std::max(0, intervalMs_));
}

void DoubleTapDetector::press(quint64 timestampMs) {
    if (down_) {
        return;
    }
    down_ = true;
    clean_ = true;
    downAt_ = timestampMs;
    if (armed_ && !within(armedAt_, timestampMs)) {
        armed_ = false;
    }
}

bool DoubleTapDetector::release(quint64 timestampMs) {
    if (!down_) {
        return false;
    }
    down_ = false;
    // 按住太久或中間按了別的鍵，就不是一次輕按 / Held too long, or another key in between: not a tap.
    if (!clean_ || !within(downAt_, timestampMs)) {
        armed_ = false;
        return false;
    }
    if (armed_ && within(armedAt_, timestampMs)) {
        armed_ = false;
        return true;
    }
    armed_ = true;
    armedAt_ = timestampMs;
    return false;
}

void DoubleTapDetector::interrupt() {
    clean_ = false;
    armed_ = false;
}

}  // namespace je
