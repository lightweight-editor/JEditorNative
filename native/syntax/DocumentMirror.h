#pragma once

#include <QObject>
#include <QString>

class QTextDocument;

namespace je {

/// 文件中的位置：行從 0 起算，欄以 UTF-16 計 / A point in the text: 0-based row, column in UTF-16 units.
struct TextPoint {
    int row = 0;
    int column = 0;
};

/// 一次文字變動，Tree-sitter 與 LSP 的增量更新都需要這些資訊。
/// One text change, carrying what both Tree-sitter's and LSP's incremental updates need.
struct DocumentChange {
    int position = 0;
    QString removedText;
    QString insertedText;
    TextPoint start;
    TextPoint oldEnd;
    TextPoint newEnd;
};

/// 從 start 起插入 text 之後的結束點 / The end point after inserting text at start.
TextPoint advancePoint(TextPoint start, const QString& text);

/// 保存 QTextDocument 的純文字副本，把 Qt 的 contentsChange 轉成真正的文字變動。
/// Keeps a plain-text copy of a QTextDocument and turns Qt's contentsChange into real text changes.
///
/// Qt also reports formatting-only changes, and sometimes reports ranges past the end of the
/// document; this filters the first and resynchronises on the second. It must be created before
/// any QSyntaxHighlighter on the same document, so the copy is current when highlighting runs.
class DocumentMirror : public QObject {
    Q_OBJECT

public:
    explicit DocumentMirror(QTextDocument* document, QObject* parent = nullptr);

    /// 文件目前的文字，換行一律是 \n / The document's current text, with \n line breaks.
    const QString& text() const { return text_; }

    /// 只計入文字變更，Qt 文件本身的版號也會因上色而改變。
    /// Track content only. Qt's document revision also advances during highlighting.
    int revision() const { return revision_; }

    /// 重新從文件讀取全部文字，並發出 reset() / Reread the whole text and emit reset().
    void resynchronise();

signals:
    void changed(const je::DocumentChange& change);
    void reset();

private:
    void onContentsChange(int position, int charsRemoved, int charsAdded);
    QString slice(int position, int length) const;

    QTextDocument* document_;
    QString text_;
    int revision_ = 0;
    void advanceRevision();
};

}  // namespace je
