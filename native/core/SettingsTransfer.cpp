#include "core/SettingsTransfer.h"

#include "core/Settings.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>

#include <array>
#include <utility>

namespace je {

namespace {

constexpr char kFormat[] = "jeditor-native-settings";
constexpr int kVersion = 1;
constexpr qsizetype kMaxKeyChars = 256;
constexpr qsizetype kMaxValueChars = 64 * 1024;
constexpr qsizetype kMaxListItems = 1000;
constexpr int kMaxValues = 10000;
constexpr char kSnippetsFile[] = "snippets.json";
constexpr char kSchemeFolder[] = "colors/";

struct CategoryName {
    SettingsCategory category;
    const char* id;
};

constexpr std::array<CategoryName, 8> kCategoryNames{{
    {SettingsCategory::Appearance, "appearance"},
    {SettingsCategory::Editor, "editor"},
    {SettingsCategory::Keymap, "keymap"},
    {SettingsCategory::Languages, "languages"},
    {SettingsCategory::Tools, "tools"},
    {SettingsCategory::Plugins, "plugins"},
    {SettingsCategory::LiveTemplates, "liveTemplates"},
    {SettingsCategory::ColorSchemes, "colorSchemes"},
}};

// 白名單：鍵的前綴與它的類別。沒列出的群組（window、project、database、run、git 等）一律不碰。
// The allowlist of key prefixes. Groups not listed (window, project, database, run, git and so on) are never touched.
const QList<std::pair<QString, SettingsCategory>>& keyRules() {
    static const QList<std::pair<QString, SettingsCategory>> rules{
        {QStringLiteral("appearance/"), SettingsCategory::Appearance},
        {QStringLiteral("markdown/"), SettingsCategory::Appearance},
        {QStringLiteral("editor/"), SettingsCategory::Editor},
        {QStringLiteral("usages/"), SettingsCategory::Editor},
        {QStringLiteral("python/"), SettingsCategory::Editor},
        {QStringLiteral("keymap/"), SettingsCategory::Keymap},
        {QStringLiteral("lsp/"), SettingsCategory::Languages},
        {QStringLiteral("linter/"), SettingsCategory::Languages},
        {QStringLiteral("terminal/"), SettingsCategory::Tools},
        {QStringLiteral("vcs/"), SettingsCategory::Tools},
        {QStringLiteral("debug/"), SettingsCategory::Tools},
    };
    return rules;
}

const char* categoryId(SettingsCategory category) {
    for (const auto& name : kCategoryNames) {
        if (name.category == category) {
            return name.id;
        }
    }
    return "";
}

std::optional<SettingsCategory> categoryFromId(const QString& id) {
    for (const auto& name : kCategoryNames) {
        if (id == QLatin1String(name.id)) {
            return name.category;
        }
    }
    return {};
}

// INI 讀回的值只有字串與字串清單；其他型別不匯出
// Values read back from INI are only strings and string lists; other types are not exported.
std::optional<QJsonValue> encodeValue(const QVariant& value) {
    if (value.typeId() == QMetaType::QStringList) {
        return QJsonArray::fromStringList(value.toStringList());
    }
    if (value.typeId() == QMetaType::QString) {
        return QJsonValue(value.toString());
    }
    return {};
}

std::optional<QVariant> decodeValue(const QJsonValue& value) {
    if (value.isString()) {
        const auto text = value.toString();
        return text.size() <= kMaxValueChars ? std::optional<QVariant>(text) : std::nullopt;
    }
    const auto array = value.toArray();
    if (!value.isArray() || array.size() > kMaxListItems) {
        return {};
    }
    QStringList items;
    for (const auto& item : array) {
        if (!item.isString() || item.toString().size() > kMaxValueChars) {
            return {};
        }
        items.append(item.toString());
    }
    return QVariant(items);
}

// 顯示用的設定值文字；從 INI 讀回的含逗號指令會變成清單 / A value's text for display. A command with commas
// read back from INI comes back as a list.
QString settingText(const QVariant& value) {
    return value.typeId() == QMetaType::QStringList ? value.toStringList().join(QStringLiteral(", ")) : value.toString();
}

bool readSmallFile(const QString& path, QByteArray& bytes) {
    QFile file(path);
    if (QFileInfo(path).isSymLink() || file.size() > kMaxSettingsFile || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    bytes = file.read(kMaxSettingsFile + 1);
    return file.error() == QFile::NoError && bytes.size() <= kMaxSettingsFile;
}

bool decodeCategories(const QJsonValue& value, QList<SettingsCategory>& categories) {
    if (!value.isArray()) {
        return false;
    }
    for (const auto& item : value.toArray()) {
        const auto category = categoryFromId(item.toString());
        if (!category || categories.contains(*category)) {
            return false;
        }
        categories.append(*category);
    }
    return true;
}

bool decodeValues(const QJsonObject& object, SettingsBundle& bundle) {
    if (object.size() > kMaxValues) {
        return false;
    }
    for (auto it = object.begin(); it != object.end(); ++it) {
        const auto category = settingsCategoryOf(it.key());
        const auto value = decodeValue(it.value());
        if (it.key().size() > kMaxKeyChars || !category || !bundle.categories.contains(*category) || !value) {
            return false;
        }
        bundle.values.insert(it.key(), *value);
    }
    return true;
}

bool decodeFiles(const QJsonObject& object, SettingsBundle& bundle) {
    if (object.size() > kMaxSettingsFiles) {
        return false;
    }
    for (auto it = object.begin(); it != object.end(); ++it) {
        const auto category = settingsFileCategory(it.key());
        auto decoded = QByteArray::fromBase64Encoding(it.value().toString().toLatin1(),
                                                      QByteArray::AbortOnBase64DecodingErrors);
        if (!it.value().isString() || !category || !bundle.categories.contains(*category) || !decoded
            || decoded.decoded.size() > kMaxSettingsFile) {
            return false;
        }
        bundle.files.insert(it.key(), std::move(decoded.decoded));
    }
    return true;
}

}  // namespace

QList<SettingsCategory> allSettingsCategories() {
    QList<SettingsCategory> categories;
    for (const auto& name : kCategoryNames) {
        categories.append(name.category);
    }
    return categories;
}

std::optional<SettingsCategory> settingsCategoryOf(const QString& key) {
    if (key == QLatin1String("plugins/disabled")) {
        return SettingsCategory::Plugins;
    }
    for (const auto& [prefix, category] : keyRules()) {
        if (key.startsWith(prefix) && key.size() > prefix.size()) {
            return category;
        }
    }
    return {};
}

std::optional<SettingsCategory> settingsFileCategory(const QString& relativePath) {
    if (relativePath == QLatin1String(kSnippetsFile)) {
        return SettingsCategory::LiveTemplates;
    }
    // 只接受 colors 底下的單一檔名，不能有子資料夾或 ..
    // Only a plain file name directly under colors, with no subfolder or "..".
    static const QRegularExpression scheme(QStringLiteral(R"(^colors/[A-Za-z0-9 _()\-][A-Za-z0-9 _().\-]{0,127}\.(json|icls)$)"));
    if (scheme.match(relativePath).hasMatch() && !relativePath.contains(QLatin1String(".."))) {
        return SettingsCategory::ColorSchemes;
    }
    return {};
}

SettingsBundle collectSettings(const QSettings& settings, const QList<SettingsCategory>& categories) {
    SettingsBundle bundle;
    bundle.categories = categories;
    for (const QString& key : settings.allKeys()) {
        const auto category = settingsCategoryOf(key);
        if (category && categories.contains(*category) && encodeValue(settings.value(key))) {
            bundle.values.insert(key, settings.value(key));
        }
    }
    return bundle;
}

bool collectSettingsFiles(SettingsBundle& bundle, const QString& configDirectory) {
    const QDir root(configDirectory);
    QStringList names;
    if (bundle.categories.contains(SettingsCategory::LiveTemplates) && root.exists(QLatin1String(kSnippetsFile))) {
        names.append(QLatin1String(kSnippetsFile));
    }
    if (bundle.categories.contains(SettingsCategory::ColorSchemes)) {
        QDirIterator files(root.filePath(QStringLiteral("colors")), {QStringLiteral("*.json"), QStringLiteral("*.icls")},
                           QDir::Files);
        while (files.hasNext()) {
            const auto name = QLatin1String(kSchemeFolder) + files.nextFileInfo().fileName();
            if (settingsFileCategory(name)) {
                names.append(name);
            }
        }
    }
    if (names.size() > kMaxSettingsFiles) {
        return false;
    }
    for (const QString& name : std::as_const(names)) {
        QByteArray bytes;
        if (!readSmallFile(root.filePath(name), bytes)) {
            return false;
        }
        bundle.files.insert(name, bytes);
    }
    return true;
}

QByteArray encodeSettings(const SettingsBundle& bundle) {
    QJsonArray categories;
    for (const auto category : bundle.categories) {
        categories.append(QLatin1String(categoryId(category)));
    }
    QJsonObject values;
    for (auto it = bundle.values.cbegin(); it != bundle.values.cend(); ++it) {
        if (const auto value = encodeValue(it.value())) {
            values.insert(it.key(), *value);
        }
    }
    QJsonObject files;
    for (auto it = bundle.files.cbegin(); it != bundle.files.cend(); ++it) {
        files.insert(it.key(), QString::fromLatin1(it.value().toBase64()));
    }
    const QJsonObject document{{"format", QLatin1String(kFormat)}, {"version", kVersion}, {"categories", categories},
                               {"settings", values},           {"files", files}};
    return QJsonDocument(document).toJson(QJsonDocument::Indented);
}

std::optional<SettingsBundle> decodeSettings(const QByteArray& data) {
    if (data.size() > kMaxSettingsExport) {
        return {};
    }
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(data, &error);
    const auto object = document.object();
    if (error.error != QJsonParseError::NoError || !document.isObject() || object.value("format").toString() != QLatin1String(kFormat)
        || object.value("version").toInt() != kVersion) {
        return {};
    }
    SettingsBundle bundle;
    if (!decodeCategories(object.value("categories"), bundle.categories)
        || !object.value("settings").isObject() || !decodeValues(object.value("settings").toObject(), bundle)
        || !object.value("files").isObject() || !decodeFiles(object.value("files").toObject(), bundle)) {
        return {};
    }
    return bundle;
}

bool writeSettingsFiles(const SettingsBundle& bundle, const QList<SettingsCategory>& chosen, const QString& configDirectory) {
    const QDir root(configDirectory);
    for (auto it = bundle.files.cbegin(); it != bundle.files.cend(); ++it) {
        const auto category = settingsFileCategory(it.key());
        if (!category || !chosen.contains(*category)) {
            continue;
        }
        const QString path = root.filePath(it.key());
        QSaveFile file(path);
        if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly)
            || file.write(it.value()) != it.value().size() || !file.commit()) {
            return false;
        }
    }
    return true;
}

bool isExecutableSettingKey(const QString& key) {
    const QLatin1StringView serverPrefix(settings_keys::kServerPrefix);
    const QLatin1StringView linterPrefix(settings_keys::kLinterPrefix);
    return (key.startsWith(serverPrefix) && key.size() > serverPrefix.size())
           || (key.startsWith(linterPrefix) && key.size() > linterPrefix.size())
           || key == QLatin1StringView(settings_keys::kGitExecutable) || key == QLatin1StringView(settings_keys::kTerminalShell)
           || key == QLatin1StringView(settings_keys::kNodeExecutable);
}

QList<ExecutableSettingChange> executableSettingChanges(const SettingsBundle& bundle, const QList<SettingsCategory>& chosen,
                                                        const QSettings& settings) {
    QList<ExecutableSettingChange> changes;
    for (auto it = bundle.values.cbegin(); it != bundle.values.cend(); ++it) {
        const auto category = settingsCategoryOf(it.key());
        if (!category || !chosen.contains(*category) || !isExecutableSettingKey(it.key())) {
            continue;
        }
        const QString incoming = settingText(it.value());
        const QVariant current = settings.value(it.key());
        // 空白表示用內建預設，不會執行匯入檔指定的程式 / Empty means the built-in default, so nothing from the import runs.
        if (!incoming.trimmed().isEmpty() && current != it.value()) {
            changes.append(ExecutableSettingChange{it.key(), settingText(current), incoming});
        }
    }
    return changes;
}

void applySettingsValues(const SettingsBundle& bundle, const QList<SettingsCategory>& chosen, QSettings& settings,
                         const QStringList& kept) {
    // 所選類別整組取代：匯出時沒有的鍵（例如自訂快捷鍵）也要移除，結果才會和來源一致；使用者拒絕的程式設定維持原值
    // Each chosen category is replaced as a whole. Keys absent from the export, such as a custom
    // shortcut, are removed too, so the result matches the source. Program settings the user declined stay as they are.
    for (const QString& key : settings.allKeys()) {
        const auto category = settingsCategoryOf(key);
        if (category && chosen.contains(*category) && bundle.categories.contains(*category) && !kept.contains(key)) {
            settings.remove(key);
        }
    }
    for (auto it = bundle.values.cbegin(); it != bundle.values.cend(); ++it) {
        const auto category = settingsCategoryOf(it.key());
        if (category && chosen.contains(*category) && !kept.contains(it.key())) {
            settings.setValue(it.key(), it.value());
        }
    }
}

}  // namespace je
