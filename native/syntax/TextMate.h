#pragma once

#include "syntax/HighlightQuery.h"

#include <QList>

#include <atomic>

namespace je {

namespace textmate {
struct Program;
}

inline constexpr qint64 kMaxTextMateBytes = 1024 * 1024;
inline constexpr qsizetype kMaxLexicalUnits = 256 * 1024;
inline constexpr qsizetype kMaxLexicalLine = 32 * 1024;
inline constexpr int kMaxLexicalMs = 500;

/// 一條 UTF-16 文字單位對應一個顏色索引，編譯與比對都在背景處理。
/// Compile and scan on a worker. One colour index per UTF-16 unit keeps offsets aligned with Qt.
using LexicalStyles = QList<TokenStyle>;

class TextMateGrammar final {
public:
    static std::shared_ptr<const TextMateGrammar> compile(const QByteArray& source, QString* error,
                                                          const std::atomic_bool* cancel = nullptr);
    const QString& scopeName() const;
    const QString& name() const;
    const QStringList& fileTypes() const;
    LexicalStyles highlight(const QString& text, const std::atomic_bool& cancel) const;

private:
    explicit TextMateGrammar(std::shared_ptr<const textmate::Program> program);
    std::shared_ptr<const textmate::Program> program_;
};

}  // namespace je
