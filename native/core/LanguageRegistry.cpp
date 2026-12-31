#include "core/LanguageRegistry.h"

#include "core/PluginFiles.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>

namespace je {

namespace {

QStringList lowerStrings(const QJsonValue& value) {
    QStringList result;
    for (const QJsonValue& entry : value.toArray()) {
        const QString text = entry.toString().trimmed().toLower();
        if (!text.isEmpty()) {
            result.append(text.startsWith(u'*') ? text.mid(1) : text);
        }
    }
    return result;
}

QList<QStringList> readServers(const QJsonValue& value) {
    QList<QStringList> servers;
    for (const QJsonValue& entry : value.toArray()) {
        QStringList command;
        for (const QJsonValue& part : entry.toArray()) {
            command.append(part.toString());
        }
        if (!command.isEmpty() && !command.first().isEmpty()) {
            servers.append(command);
        }
    }
    return servers;
}

TreeSitterGrammarSpec readTreeSitter(const QJsonObject& object, const QString& directory) {
    TreeSitterGrammarSpec spec;
    if (object.isEmpty()) {
        return spec;
    }
    const QString library = object.value("library").toString();
    const QString highlights = object.value("highlights").toString();
    spec.library = pluginChild(directory, library);
    spec.symbol = object.value("symbol").toString();
    spec.highlights = pluginChild(directory, highlights);
    return spec;
}

LanguageDefinition readLanguage(const QJsonObject& object, const PluginInfo& plugin) {
    LanguageDefinition language;
    language.id = object.value("id").toString().trimmed();
    language.name = object.value("name").toString(language.id);
    language.pluginId = plugin.id;
    for (const QString& extension : lowerStrings(object.value("extensions"))) {
        language.extensions.append(extension.startsWith(u'.') ? extension.mid(1) : extension);
    }
    language.filenames = lowerStrings(object.value("filenames"));
    language.lineComment = object.value("lineComment").toString();
    const QJsonArray block = object.value("blockComment").toArray();
    language.blockCommentStart = block.at(0).toString();
    language.blockCommentEnd = block.at(1).toString();
    language.indentAfter = object.value("indentAfter").toString();
    language.servers = readServers(object.value("servers"));
    language.highlight = object.value("highlight").toObject();
    const auto textMate = object.value("textMate").toString();
    if (validPluginPath(textMate)) {
        language.textMate = {plugin.directory, textMate};
    }
    language.treeSitter = readTreeSitter(object.value("treeSitter").toObject(), plugin.directory);
    return language;
}

}  // namespace

QList<LanguageDefinition> parseLanguages(const PluginInfo& plugin) {
    QList<LanguageDefinition> result;
    for (const QJsonValue& value : plugin.languages) {
        LanguageDefinition language = readLanguage(value.toObject(), plugin);
        if (!language.id.isEmpty()) {
            result.append(language);
        }
    }
    return result;
}

QStringList openableExtensions(const QList<LanguageDefinition>& languages) {
    // 沒有對應語言，但開發時常看的文字檔 / Text files with no language of their own that developers often read.
    QStringList result{"txt", "log", "diff", "patch", "env"};
    // Windows 按兩下是執行批次檔，設成用編輯器開會讓它們不再執行
    // Windows runs batch files on a double-click; making the editor their default would stop that.
    static const QStringList executed{"bat", "cmd"};
    static const QRegularExpression valid(QRegularExpression::anchoredPattern(QStringLiteral("[\\w+-]+")));
    const auto add = [&result](const QString& extension) {
        if (valid.match(extension).hasMatch() && !executed.contains(extension) && !result.contains(extension)) {
            result.append(extension);
        }
    };
    for (const LanguageDefinition& language : languages) {
        for (const QString& extension : language.extensions) {
            add(extension);
        }
        // 系統把 .editorconfig 這種檔名整個當成副檔名 / The system takes a whole name such as .editorconfig for an extension.
        for (const QString& filename : language.filenames) {
            if (filename.startsWith(u'.')) {
                add(filename.sliced(1));
            }
        }
    }
    result.sort();
    return result;
}

LanguageRegistry& LanguageRegistry::instance() {
    static LanguageRegistry registry = [] {
        LanguageRegistry created;
        created.rebuild(PluginRegistry::instance().plugins());
        return created;
    }();
    return registry;
}

void LanguageRegistry::rebuild(const QList<PluginInfo>& plugins) {
    languages_.clear();
    byId_.clear();
    byExtension_.clear();
    byFilename_.clear();
    for (const PluginInfo& plugin : plugins) {
        if (!plugin.enabled) {
            continue;
        }
        for (const LanguageDefinition& language : parseLanguages(plugin)) {
            // 後面的外掛取代同 id 的語言，副檔名也跟著改指向它
            // A later plugin replaces a language with the same id, and its extensions point to it.
            const qsizetype index = byId_.value(language.id, languages_.size());
            if (index == languages_.size()) {
                languages_.append(language);
            } else {
                languages_[index] = language;
            }
            byId_.insert(language.id, index);
            // 僅提供語法上色的套件不接管已有的語言。使用者仍可在狀態列選擇匯入的模式。
            // A syntax-only bundle leaves existing language services in place. Its mode remains selectable.
            const bool fallback = !language.textMate.file.isEmpty() && language.servers.isEmpty() && language.treeSitter.isEmpty();
            for (const QString& extension : language.extensions) {
                if (!fallback || !byExtension_.contains(extension)) {
                    byExtension_.insert(extension, index);
                }
            }
            for (const QString& filename : language.filenames) {
                if (!fallback || !byFilename_.contains(filename)) {
                    byFilename_.insert(filename, index);
                }
            }
        }
    }
}

const LanguageDefinition* LanguageRegistry::byId(const QString& id) const {
    const auto it = byId_.constFind(id);
    return it == byId_.cend() ? nullptr : &languages_[*it];
}

QString LanguageRegistry::idForPath(const QString& path) const {
    const QFileInfo info(path);
    // 完整檔名優先（Dockerfile、requirements.txt），再看副檔名
    // The whole file name first (Dockerfile, requirements.txt), then the extension.
    const auto name = info.fileName().toLower();
    const auto byName = byFilename_.constFind(name);
    if (byName != byFilename_.cend()) {
        return languages_[*byName].id;
    }
    for (auto dot = name.indexOf(u'.'); dot >= 0; dot = name.indexOf(u'.', dot + 1)) {
        const auto bySuffix = byExtension_.constFind(name.mid(dot + 1));
        if (bySuffix != byExtension_.cend()) {
            return languages_[*bySuffix].id;
        }
    }
    return {};
}

}  // namespace je
