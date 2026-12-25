#include "core/AgentTools.h"

#include "core/LspTypes.h"
#include "core/McpProtocol.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

#include <algorithm>

namespace je {

namespace {

constexpr qsizetype kMaxEditChars = 1024 * 1024;

QJsonObject stringField(const char* description) {
    return {{"type", "string"}, {"description", QLatin1String(description)}};
}

QJsonObject editSchema(const QJsonObject& properties, const QJsonArray& required) {
    return {{"type", "object"}, {"properties", properties}, {"required", required}, {"additionalProperties", false}};
}

QJsonObject definition(const QString& name, const QString& description, const QJsonObject& schema) {
    return {{"name", name}, {"description", description}, {"input_schema", schema}, {"eager_input_streaming", true}};
}

const QSet<QString>& readTools() {
    static const QSet<QString> names{QStringLiteral("read_file"), QStringLiteral("list_files"), QStringLiteral("search_text")};
    return names;
}

QJsonObject schemaOf(const QString& name) {
    for (const QJsonValue& value : agentToolDefinitions()) {
        if (value.toObject().value("name").toString() == name) {
            return value.toObject().value("input_schema").toObject();
        }
    }
    return {};
}

}  // namespace

QJsonArray agentToolDefinitions() {
    QJsonArray tools;
    for (const QJsonValue& value : mcpTools(McpAccess::Read)) {
        const QJsonObject tool = value.toObject();
        if (readTools().contains(tool.value("name").toString())) {
            tools.append(definition(tool.value("name").toString(), tool.value("description").toString(), tool.value("inputSchema").toObject()));
        }
    }
    const QJsonObject path = stringField("A path relative to the project root, or absolute inside it.");
    tools.append(definition(QLatin1String(kAgentEditTool),
                            QStringLiteral("Replace one exact, unique piece of text in a project file with new text. Include enough "
                                           "surrounding lines in old_text to make it unique. The user reviews and approves each edit; "
                                           "a declined edit returns an error."),
                            editSchema({{"path", path},
                                        {"old_text", stringField("The exact text to replace; it must occur exactly once.")},
                                        {"new_text", stringField("The replacement text.")}},
                                       {"path", "old_text", "new_text"})));
    tools.append(definition(QLatin1String(kAgentCreateTool),
                            QStringLiteral("Create a new project file with the given content. Fails if the file exists. The user "
                                           "reviews and approves it."),
                            editSchema({{"path", path}, {"content", stringField("The whole content of the new file.")}}, {"path", "content"})));
    return tools;
}

bool agentToolEdits(const QString& name) {
    return name == QLatin1String(kAgentEditTool) || name == QLatin1String(kAgentCreateTool);
}

QString validateAgentInput(const QString& name, const QJsonObject& input) {
    const QJsonObject schema = schemaOf(name);
    if (schema.isEmpty()) {
        return QStringLiteral("Unknown tool %1.").arg(name);
    }
    const QJsonObject properties = schema.value("properties").toObject();
    for (const QJsonValue& field : schema.value("required").toArray()) {
        if (!input.contains(field.toString())) {
            return QStringLiteral("Missing field %1.").arg(field.toString());
        }
    }
    for (auto it = input.constBegin(); it != input.constEnd(); ++it) {
        const QString type = properties.value(it.key()).toObject().value("type").toString();
        const bool ok = type == QLatin1String("string")    ? it.value().isString() && it.value().toString().size() <= kMaxEditChars
                        : type == QLatin1String("integer") ? it.value().isDouble()
                                                           : false;
        if (!ok) {
            return QStringLiteral("Field %1 is not allowed or has the wrong type.").arg(it.key());
        }
    }
    return {};
}

std::optional<QString> applyAgentEdit(const QString& text, const QString& oldText, const QString& newText, QString* error) {
    const qsizetype first = oldText.isEmpty() ? -1 : text.indexOf(oldText);
    if (first < 0) {
        *error = QStringLiteral("old_text was not found in the file.");
        return {};
    }
    if (text.indexOf(oldText, first + 1) >= 0) {
        *error = QStringLiteral("old_text occurs more than once; include more surrounding lines.");
        return {};
    }
    QString result = text;
    result.replace(first, oldText.size(), newText);
    return result;
}

QJsonObject agentToolResult(const QString& toolUseId, const QString& text, bool isError) {
    QJsonObject result{{"type", "tool_result"}, {"tool_use_id", toolUseId}, {"content", text}};
    if (isError) {
        result.insert("is_error", true);
    }
    return result;
}

// 隱藏的路徑（.git、.venv…）不讓代理改：例如 .git/hooks 裡的檔案會被執行
// Hidden paths (.git, .venv…) are off limits to the agent: files in .git/hooks, for example, get executed.
bool agentMayWrite(const QString& root, const QString& path) {
    const QString relative = QDir(root).relativeFilePath(path);
    const QStringList parts = relative.split(u'/');
    if (relative.startsWith(QStringLiteral("..")) || std::any_of(parts.cbegin(), parts.cend(), [](const QString& part) {
            return part.isEmpty() || part.startsWith(u'.');
        })) {
        return false;
    }
    // 最近一層已存在的資料夾不能經由連結跑到專案外 / The nearest existing folder must not lead outside through a link.
    QString folder = QFileInfo(path).absolutePath();
    while (!QFileInfo::exists(folder) && folder.size() > root.size()) {
        folder = QFileInfo(folder).absolutePath();
    }
    const QString real = QFileInfo(folder).canonicalFilePath();
    return pathKey(real) == pathKey(QFileInfo(root).canonicalFilePath())
           || pathKey(real).startsWith(pathKey(QFileInfo(root).canonicalFilePath()) + u'/');
}

}  // namespace je
