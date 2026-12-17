#pragma once

#include "core/SnippetCatalog.h"

#include <QList>
#include <QObject>
#include <QTextCursor>

#include <memory>

class QKeyEvent;

namespace je {

class CodeEditor;

/// 所有即時範本：內建、外掛提供的與使用者的 snippets.json；第一次用到時才讀。
/// Every live template: built-in, from plugins and the user's snippets.json, read on first use.
class SnippetLibrary final : public QObject {
    Q_OBJECT

public:
    static SnippetLibrary& instance();
    QList<Snippet> forLanguage(const QString& languageId, SnippetMode mode = SnippetMode::Insert) const {
        return catalog_.forLanguage(languageId, mode);
    }
    std::optional<Snippet> find(const QString& languageId, const QString& trigger, SnippetMode mode = SnippetMode::Insert) const {
        return catalog_.find(languageId, trigger, mode);
    }
    void reload();
    void documentSaved(const QString& path);
    static QString userFile();

signals:
    void invalidated();
    void changed();

private:
    SnippetLibrary();
    const QString userKey_;
    SnippetCatalog catalog_;
    std::shared_ptr<std::atomic_bool> cancel_;
};

/// 一個編輯器的即時範本：Tab 展開縮寫、在欄位間跳、同編號欄位同步修改。
/// Live templates in one editor: Tab expands a trigger, moves between fields, and keeps fields with
/// the same number in step.
class SnippetController : public QObject {
    Q_OBJECT

public:
    explicit SnippetController(CodeEditor* editor);

    /// 在游標處插入範本（Ctrl+J 選的），取代游標前已打的縮寫 / Insert a template at the caret, replacing a typed trigger.
    bool insert(const Snippet& snippet);
    bool surround(const Snippet& snippet);
    bool isActive() const { return !fields_.isEmpty(); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // 一個欄位出現的地方：起點在插入時不動、終點會跟著長，所以打字時範圍會包住新字
    // Where a field occurs: the start keeps its place on insertion and the end grows, so typed text
    // stays inside the range.
    struct Occurrence {
        QTextCursor start;
        QTextCursor end;
    };
    struct Field {
        int index = 0;
        QList<Occurrence> occurrences;
    };

    bool tryExpand();
    bool handleWithMirrors(QEvent* event);
    bool typeIntoField(const QKeyEvent* key);
    bool expand(const Snippet& snippet, int replaceFrom);
    bool apply(QTextCursor cursor, const SnippetExpansion& expansion);
    void selectField(int position);
    /// 把第 source 處的文字抄到同一欄位的其他地方 / Copy occurrence source's text to the field's other places.
    void syncMirrors(int source = 0);
    void highlightFields();
    void finish();

    CodeEditor* editor_;
    QList<Field> fields_;
    int current_ = 0;
    int insertionStep_ = 0;
    bool syncing_ = false;
    bool handlingKey_ = false;
};

}  // namespace je
