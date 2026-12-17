#include "core/JsonTranslator.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

namespace je {

bool JsonTranslator::loadJson(const QByteArray& json) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return false;
    }
    const QJsonObject object = document.object();
    table_.reserve(table_.size() + object.size());
    for (auto it = object.begin(); it != object.end(); ++it) {
        const QString value = it.value().toString();
        // 空白譯文表示還沒翻：留給下一個翻譯器或原文 / An empty value is untranslated: left to the next translator.
        if (!value.isEmpty()) {
            table_.insert(it.key(), value);
        }
    }
    return true;
}

bool JsonTranslator::loadFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && loadJson(file.readAll());
}

QString JsonTranslator::translate(const char* context, const char* sourceText, const char* disambiguation, int n) const {
    Q_UNUSED(disambiguation)
    Q_UNUSED(n)
    if (sourceText == nullptr || table_.isEmpty()) {
        return {};
    }
    const QString source = QString::fromUtf8(sourceText);
    if (context != nullptr) {
        // 類別名稱可寫成 je::Name 或 Name（外掛文件用後者）/ A class context may be written je::Name or Name (the plugin docs use the latter).
        QString name = QString::fromUtf8(context);
        for (int attempt = 0; attempt < 2; ++attempt) {
            const auto withContext = table_.constFind(name + u'|' + source);
            if (withContext != table_.constEnd()) {
                return withContext.value();
            }
            if (!name.startsWith(QStringLiteral("je::"))) {
                break;
            }
            name = name.mid(QStringLiteral("je::").size());
        }
    }
    return table_.value(source);
}

QList<InterfaceLanguage> builtInLanguages() {
    return {
        {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("zh_TW"), QStringLiteral("繁體中文")},
        {QStringLiteral("zh_CN"), QStringLiteral("简体中文")},
        {QStringLiteral("ja"), QStringLiteral("日本語")},
    };
}

QString resolveInterfaceLocale(const QString& configured, const QString& systemLocale) {
    if (!configured.isEmpty()) {
        return configured;
    }
    // 台灣、香港、澳門與繁體字（Hant）用繁中，其他中文用簡中
    // Taiwan, Hong Kong, Macau and the Hant script get Traditional Chinese; other Chinese gets Simplified.
    if (systemLocale.startsWith(QStringLiteral("ja"))) {
        return QStringLiteral("ja");
    }
    if (systemLocale.startsWith(QStringLiteral("zh"))) {
        const bool traditional = systemLocale.contains(QStringLiteral("TW")) || systemLocale.contains(QStringLiteral("HK"))
                                 || systemLocale.contains(QStringLiteral("MO")) || systemLocale.contains(QStringLiteral("Hant"));
        return traditional ? QStringLiteral("zh_TW") : QStringLiteral("zh_CN");
    }
    return QStringLiteral("en");
}

}  // namespace je
