#include "core/PluginCommands.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>

namespace je {

namespace {

const QRegularExpression& variablePattern() {
    static const QRegularExpression pattern(QStringLiteral(R"re(\$\{([A-Za-z]+)(?::([^}]*))?\})re"));
    return pattern;
}

QStringList stringList(const QJsonValue& value) {
    QStringList result;
    for (const QJsonValue& item : value.toArray()) {
        result.append(item.toString());
    }
    return result;
}

CommandWhen parseWhen(const QJsonValue& value) {
    const QJsonObject object = value.toObject();
    return {stringList(object.value("files")), stringList(object.value("languages")), stringList(object.value("projectFiles"))};
}

// 範本或指令的 body 可以是字串或一行一個元素的陣列 / A body is a string or an array of lines.
QString bodyText(const QJsonValue& value) {
    return value.isArray() ? stringList(value).join(u'\n') : value.toString();
}

bool isCommandArray(const QJsonValue& value) {
    const QJsonArray array = value.toArray();
    if (array.isEmpty() || array.first().toString().trimmed().isEmpty()) {
        return false;
    }
    return std::all_of(array.cbegin(), array.cend(), [](const QJsonValue& item) { return item.isString(); });
}

// 一個變數的值；不認得的變數回傳空值，呼叫端會原樣保留
// A variable's value; an unknown variable yields nothing and is kept as written by the caller.
std::optional<QString> variableValue(const QString& name, const QString& argument, const CommandContext& context) {
    const QFileInfo file(context.file);
    const bool hasFile = !context.file.isEmpty();
    if (name == QStringLiteral("file")) {
        return QDir::toNativeSeparators(context.file);
    }
    if (name == QStringLiteral("fileDir")) {
        return hasFile ? QDir::toNativeSeparators(file.absolutePath()) : QString();
    }
    if (name == QStringLiteral("fileName")) {
        return hasFile ? file.fileName() : QString();
    }
    if (name == QStringLiteral("fileBase")) {
        return hasFile ? file.completeBaseName() : QString();
    }
    if (name == QStringLiteral("relativeFile")) {
        return hasFile && !context.projectRoot.isEmpty() ? QDir(context.projectRoot).relativeFilePath(context.file) : QString();
    }
    if (name == QStringLiteral("projectRoot")) {
        return QDir::toNativeSeparators(context.projectRoot);
    }
    if (name == QStringLiteral("selection")) {
        return context.selection;
    }
    if (name == QStringLiteral("line")) {
        return context.line > 0 ? QString::number(context.line) : QString();
    }
    if (name == QStringLiteral("column")) {
        return context.column > 0 ? QString::number(context.column) : QString();
    }
    if (name == QStringLiteral("python")) {
        return QDir::toNativeSeparators(context.python);
    }
    if (name == QStringLiteral("pluginDir")) {
        return QDir::toNativeSeparators(context.pluginDir);
    }
    if (name == QStringLiteral("setting")) {
        return context.settings.value(argument);
    }
    if (name == QStringLiteral("input")) {
        return context.inputs.value(argument);
    }
    return std::nullopt;
}

QString substitute(const QString& text, const CommandContext& context, bool* hadVariable, bool* allEmpty) {
    QString result;
    qsizetype last = 0;
    QRegularExpressionMatchIterator it = variablePattern().globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        result += QStringView(text).mid(last, match.capturedStart() - last);
        last = match.capturedEnd();
        const std::optional<QString> value = variableValue(match.captured(1), match.captured(2), context);
        if (!value) {
            result += match.captured(0);
            continue;
        }
        *hadVariable = true;
        *allEmpty = *allEmpty && value->isEmpty();
        result += *value;
    }
    result += QStringView(text).mid(last);
    return result;
}

bool isBatchFile(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QStringLiteral("cmd") || suffix == QStringLiteral("bat");
}

}  // namespace

CommandOutput commandOutputFromName(const QString& name, bool* ok) {
    static const QHash<QString, CommandOutput> outputs = {
        {QStringLiteral("run"), CommandOutput::Run},
        {QStringLiteral("terminal"), CommandOutput::Terminal},
        {QStringLiteral("log"), CommandOutput::Log},
        {QStringLiteral("replaceSelection"), CommandOutput::ReplaceSelection},
        {QStringLiteral("replaceDocument"), CommandOutput::ReplaceDocument},
        {QStringLiteral("silent"), CommandOutput::Silent},
    };
    const QString key = name.isEmpty() ? QStringLiteral("run") : name;
    *ok = outputs.contains(key);
    return outputs.value(key, CommandOutput::Run);
}

QList<PluginCommand> parsePluginCommands(const QJsonArray& array, const QString& pluginId, QStringList* warnings) {
    QList<PluginCommand> commands;
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        PluginCommand command;
        command.pluginId = pluginId;
        command.id = object.value("id").toString().trimmed();
        command.title = object.value("title").toString().trimmed();
        bool outputOk = false;
        command.output = commandOutputFromName(object.value("output").toString(), &outputOk);
        if (command.id.isEmpty() || command.title.isEmpty() || !isCommandArray(object.value("command")) || !outputOk) {
            warnings->append(QStringLiteral("command '%1': needs an id, a title, a non-empty command array and a known output")
                                 .arg(command.id));
            continue;
        }
        command.menu = object.value("menu").toString().trimmed();
        command.command = stringList(object.value("command"));
        command.workingDirectory = object.value("workingDirectory").toString(QStringLiteral("${projectRoot}"));
        command.when = parseWhen(object.value("when"));
        command.shortcut = object.value("shortcut").toString().trimmed();
        command.confirm = object.value("confirm").toString();
        const QJsonObject environment = object.value("env").toObject();
        for (auto it = environment.begin(); it != environment.end(); ++it) {
            command.environment.append({it.key(), it.value().toString()});
        }
        commands.append(command);
    }
    return commands;
}

QList<PluginFormatter> parsePluginFormatters(const QJsonArray& array, const QString& pluginId, QStringList* warnings) {
    QList<PluginFormatter> formatters;
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        const QStringList languages = stringList(object.value("languages"));
        if (languages.isEmpty() || !isCommandArray(object.value("command"))) {
            warnings->append(QStringLiteral("formatter: needs languages and a non-empty command array"));
            continue;
        }
        formatters.append({pluginId, languages, stringList(object.value("command")), parseWhen(object.value("when"))});
    }
    return formatters;
}

QList<PluginLanguageServer> parsePluginLanguageServers(const QJsonArray& array, const QString& pluginId, QStringList* warnings) {
    QList<PluginLanguageServer> servers;
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        const QString language = object.value("language").toString().trimmed();
        if (language.isEmpty() || !isCommandArray(object.value("command"))) {
            warnings->append(QStringLiteral("language server: needs a language and a non-empty command array"));
            continue;
        }
        servers.append({pluginId, language, stringList(object.value("command")), parseWhen(object.value("when"))});
    }
    return servers;
}

QList<PluginFileTemplate> parsePluginFileTemplates(const QJsonArray& array, const QString& pluginId, QStringList* warnings) {
    QList<PluginFileTemplate> templates;
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        PluginFileTemplate entry{pluginId, object.value("name").toString().trimmed(),
                                 object.value("extension").toString().trimmed(), bodyText(object.value("body"))};
        if (entry.extension.startsWith(u'.')) {
            entry.extension.remove(0, 1);
        }
        if (entry.name.isEmpty() || entry.extension.isEmpty()) {
            warnings->append(QStringLiteral("file template: needs a name and an extension"));
            continue;
        }
        templates.append(entry);
    }
    return templates;
}

QList<PluginSetting> parsePluginSettings(const QJsonArray& array, QStringList* warnings) {
    static const QRegularExpression keyPattern(QStringLiteral("^[A-Za-z][A-Za-z0-9_.-]*$"));
    QList<PluginSetting> settings;
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        const QString key = object.value("key").toString().trimmed();
        if (!keyPattern.match(key).hasMatch()) {
            warnings->append(QStringLiteral("setting '%1': the key must be a letter followed by letters, digits, _ . or -").arg(key));
            continue;
        }
        settings.append({key, object.value("title").toString(key), object.value("default").toString()});
    }
    return settings;
}

bool commandApplies(const CommandWhen& when, const CommandContext& context, const PathExists& exists) {
    if (!when.files.isEmpty()) {
        const QString name = QFileInfo(context.file).fileName();
        const bool matched = !name.isEmpty() && std::any_of(when.files.cbegin(), when.files.cend(), [&name](const QString& glob) {
            return QRegularExpression(QRegularExpression::wildcardToRegularExpression(glob),
                                      QRegularExpression::CaseInsensitiveOption)
                .match(name)
                .hasMatch();
        });
        if (!matched) {
            return false;
        }
    }
    if (!when.languages.isEmpty() && !when.languages.contains(context.language)) {
        return false;
    }
    if (!when.projectFiles.isEmpty()) {
        const QDir root(context.projectRoot);
        return !context.projectRoot.isEmpty()
               && std::any_of(when.projectFiles.cbegin(), when.projectFiles.cend(),
                              [&root, &exists](const QString& name) { return exists(root.filePath(name)); });
    }
    return true;
}

QStringList commandInputPrompts(const QStringList& arguments, const QList<std::pair<QString, QString>>& environment) {
    QStringList texts = arguments;
    for (const auto& [name, value] : environment) {
        texts.append(value);
    }
    QStringList prompts;
    for (const QString& text : std::as_const(texts)) {
        QRegularExpressionMatchIterator it = variablePattern().globalMatch(text);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            if (match.captured(1) == QStringLiteral("input") && !prompts.contains(match.captured(2))) {
                prompts.append(match.captured(2));
            }
        }
    }
    return prompts;
}

QStringList substituteCommandArguments(const QStringList& arguments, const CommandContext& context) {
    QStringList result;
    for (const QString& argument : arguments) {
        bool hadVariable = false;
        bool allEmpty = true;
        const QString value = substitute(argument, context, &hadVariable, &allEmpty);
        if (!(hadVariable && allEmpty)) {
            result.append(value);
        }
    }
    return result;
}

QString substituteCommandText(const QString& text, const CommandContext& context) {
    bool hadVariable = false;
    bool allEmpty = true;
    return substitute(text, context, &hadVariable, &allEmpty);
}

QString resolveCommandProgram(const QString& program, const QStringList& extraDirs, const QStringList& pathDirs,
                              const QStringList& extensions, const PathExists& exists) {
    // Windows 上沒有副檔名的同名檔常是給 Unix 殼層的腳本（例如 node 資料夾裡的 npm），所以只試 PATHEXT
    // On Windows a same-named file without an extension is often a Unix shell script (npm in the node
    // folder, say), so only PATHEXT names are tried.
    const bool hasExtension = extensions.isEmpty() || extensions.contains(u'.' + QFileInfo(program).suffix(), Qt::CaseInsensitive);
    const auto candidates = [&](const QString& base) {
        QStringList names;
        if (hasExtension) {
            names.append(base);
        }
        for (const QString& extension : extensions) {
            names.append(base + extension.toLower());
        }
        return names;
    };
    if (QDir::isAbsolutePath(program) || program.contains(u'/') || program.contains(u'\\')) {
        for (const QString& name : candidates(program)) {
            if (exists(name)) {
                return QDir::cleanPath(name);
            }
        }
        return {};
    }
    for (const QString& directory : extraDirs + pathDirs) {
        for (const QString& name : candidates(QDir(directory).filePath(program))) {
            if (!directory.isEmpty() && exists(name)) {
                return QDir::cleanPath(name);
            }
        }
    }
    return {};
}

LaunchPlan planLaunch(const QString& resolvedProgram, const QStringList& arguments, const PathExists& exists) {
    if (!isBatchFile(resolvedProgram)) {
        return {resolvedProgram, arguments, {}, {}};
    }
    // npm、npx：Node.js 安裝裡就有它們的 JavaScript 入口，用 node 直接跑，不經 cmd
    // npm and npx: the Node.js install holds their JavaScript entry points, run straight through node.
    const QFileInfo batch(resolvedProgram);
    const QString base = batch.completeBaseName().toLower();
    if (base == QStringLiteral("npm") || base == QStringLiteral("npx")) {
        const QDir directory = batch.absoluteDir();
        const QString node = directory.filePath(QStringLiteral("node.exe"));
        const QString script = directory.filePath(QStringLiteral("node_modules/npm/bin/%1-cli.js").arg(base));
        if (exists(node) && exists(script)) {
            return {QDir::cleanPath(node), QStringList{QDir::toNativeSeparators(script)} + arguments, {}, {}};
        }
    }
    static const QRegularExpression unsafe(QStringLiteral("[\"%!\\r\\n]"));
    QString line = u'"' + QDir::toNativeSeparators(resolvedProgram) + u'"';
    for (const QString& argument : arguments) {
        if (unsafe.match(argument).hasMatch()) {
            return {{}, {}, {}, QStringLiteral("refusing to pass %1 to a batch file: it contains \" % ! or a line break, which cmd.exe cannot escape safely")
                                    .arg(argument)};
        }
        line += QStringLiteral(" \"%1\"").arg(argument);
    }
    // /d 不跑 AutoRun、/v:off 不展開 !、/s 讓 cmd 只拿掉最外層引號；引號內的 & | < > ^ 都是字面字元
    // /d skips AutoRun, /v:off disables ! expansion and /s makes cmd strip only the outer quotes; inside
    // quotes & | < > ^ are literal characters.
    const QString shell = qEnvironmentVariableIsSet("ComSpec") ? qEnvironmentVariable("ComSpec") : QStringLiteral("cmd.exe");
    return {shell, {}, QStringLiteral("/d /v:off /s /c \"%1\"").arg(line), {}};
}

}  // namespace je
