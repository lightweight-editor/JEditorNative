#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <optional>

namespace je {

/// 編碼選單的一項：顯示名稱與 Qt（ICU）認得的編碼名稱；utf-8-bom 是帶 BOM 的 UTF-8。
/// One entry of the encoding menu: the display label and the name Qt (ICU) knows; "UTF-8 BOM" is
/// UTF-8 with a byte-order mark.
struct EncodingChoice {
    QString label;
    QString name;
};

/// 選單上的編碼，依常用程度排列 / The encodings on the menu, most common first.
QList<EncodingChoice> encodingChoices();

/// 這台機器的 Qt 能不能用這個編碼 / Whether Qt on this machine can use the encoding.
bool isEncodingAvailable(const QString& name);

inline constexpr char kUtf8BomName[] = "UTF-8 BOM";

/// 用指定編碼解碼；BOM 會被去掉。無法使用該編碼時回傳空值。
/// Decode with the named encoding, dropping a BOM; nothing when the encoding is unavailable.
std::optional<QString> decodeText(const QByteArray& bytes, const QString& name);
/// 編碼不能用，或有字元在這個編碼裡表示不了時回傳空值 / Nothing when the encoding is unavailable or a character cannot be encoded.
std::optional<QByteArray> encodeText(const QString& text, const QString& name);

/// 讀檔時自動判斷：BOM、合法的 UTF-8、最後才用系統編碼 / Detect on load: a BOM, valid UTF-8, the system encoding last.
QString detectEncoding(const QByteArray& bytes);

/// 換行符號的名稱（LF、CRLF、CR）與實際字串 / Line separator names (LF, CRLF, CR) and their strings.
QString lineSeparatorName(const QString& separator);
QString lineSeparatorFromName(const QString& name);

}  // namespace je
