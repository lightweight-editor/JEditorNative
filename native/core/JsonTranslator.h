#pragma once

#include <QHash>
#include <QString>
#include <QTranslator>

namespace je {

/// 讀 JSON 翻譯表的翻譯器：{"原文": "譯文", "Context|原文": "譯文"}。
/// 不用 Qt Linguist 的 .qm，外掛作者用任何文字編輯器就能加一種語言；查表只是一次雜湊查詢。
/// A translator reading a JSON table: {"source": "translation", "Context|source": "translation"}.
/// No Qt Linguist .qm files, so plugin authors can add a language with any text editor; a lookup is
/// one hash probe.
class JsonTranslator : public QTranslator {
public:
    using QTranslator::QTranslator;

    /// 載入（可多次，後載入的覆蓋先前的）；JSON 不合法時回傳 false。
    /// Load a table (repeatable; later tables override earlier ones); false when the JSON is invalid.
    bool loadJson(const QByteArray& json);
    bool loadFile(const QString& path);
    using Table = QHash<QString, QString>;
    const Table& table() const { return table_; }
    void append(const Table& additions) { table_.insert(additions); }

    QString translate(const char* context, const char* sourceText, const char* disambiguation = nullptr,
                      int n = -1) const override;
    bool isEmpty() const override { return table_.isEmpty(); }
    qsizetype size() const { return table_.size(); }

private:
    QHash<QString, QString> table_;
};

/// 內建的介面語言：locale 代碼與它自己的名稱 / The built-in interface languages: locale codes and native names.
struct InterfaceLanguage {
    QString locale;
    QString name;
};
QList<InterfaceLanguage> builtInLanguages();

/// 設定值是空字串（跟隨系統）時，依系統語言挑一個內建語言。
/// When the setting is empty (follow the system), pick a built-in language for the system locale.
QString resolveInterfaceLocale(const QString& configured, const QString& systemLocale);

}  // namespace je
