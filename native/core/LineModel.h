#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

#include <array>
#include <atomic>

namespace je {

/// 本機的整行補全模型：從專案自己的程式碼學一個 n-gram 模型（最多看前 3 個詞元），離線、不送出任何東西。
/// A local full-line completion model: an n-gram model (up to three tokens of context) learned from the project's
/// own code. It works offline and sends nothing anywhere.
class LineModel {
public:
    static constexpr int kOrder = 3;
    static constexpr int kMaxContexts = 200000;
    static constexpr int kMaxVocabulary = 60000;
    static constexpr int kMaxTokens = 16;

    /// 學一份原始碼；只在工作執行緒呼叫 / Learn from one source file; worker only.
    void learn(const QString& source);
    /// 依游標前的文字補完這一行；沒把握時回傳空字串 / Complete the current line from the text before the caret;
    /// returns nothing when unsure.
    QString complete(const QString& textBeforeCaret) const;
    qsizetype contexts() const { return next_.size(); }

    static QStringList tokenize(const QString& line);
    /// 把詞元接回程式碼，空白依 Python 慣例 / Join tokens back into code with Python-style spacing.
    static QString join(const QStringList& tokens, int depth = 0);

    /// 只在工作執行緒呼叫：從專案的 .py 檔學習 / Worker only: learn from the project's .py files.
    static LineModel train(const QStringList& files, const std::atomic_bool& cancel);

private:
    static constexpr int kSlots = 4;
    /// 每個前文只留最常見的幾個下一個詞元（Misra–Gries），記憶體固定 / Each context keeps only its most frequent next
    /// tokens (Misra–Gries), so memory stays fixed per context.
    struct Next {
        std::array<quint32, kSlots> ids{};
        std::array<quint16, kSlots> counts{};
        quint32 total = 0;
    };

    quint32 idOf(const QString& token);
    quint32 findId(const QString& token) const;
    static quint64 contextKey(const quint32* ids, int order);
    void count(quint64 context, quint32 token);
    quint32 predict(const QList<quint32>& context) const;

    QHash<QString, quint32> ids_;
    QStringList vocabulary_{QString()};
    QHash<quint64, Next> next_;
};

}  // namespace je
