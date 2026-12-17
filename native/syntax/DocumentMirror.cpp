#include "syntax/DocumentMirror.h"

#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

#include <algorithm>
#include <limits>

namespace je {

namespace {

QString normalised(QString text) {
    text.replace(QChar::ParagraphSeparator, u'\n');
    return text;
}

}  // namespace

TextPoint advancePoint(TextPoint start, const QString& text) {
    const qsizetype lastBreak = text.lastIndexOf(u'\n');
    if (lastBreak < 0) {
        return {start.row, start.column + static_cast<int>(text.size())};
    }
    return {start.row + static_cast<int>(text.count(u'\n')), static_cast<int>(text.size() - lastBreak - 1)};
}

DocumentMirror::DocumentMirror(QTextDocument* document, QObject* parent)
    : QObject(parent), document_(document), text_(normalised(document->toRawText())) {
    // 沒有版面配置的文件不會發出 contentsChange，所以確保它有一個
    // A document without a layout never emits contentsChange, so make sure it has one.
    document->documentLayout();
    connect(document, &QTextDocument::contentsChange, this, &DocumentMirror::onContentsChange);
}

void DocumentMirror::advanceRevision() {
    revision_ = revision_ == std::numeric_limits<int>::max() ? 0 : revision_ + 1;
}

void DocumentMirror::resynchronise() {
    auto text = normalised(document_->toRawText());
    if (text != text_) {
        text_ = std::move(text);
        advanceRevision();
    }
    emit reset();
}

QString DocumentMirror::slice(int position, int length) const {
    if (length <= 0) {
        return {};
    }
    QTextCursor cursor(document_);
    cursor.setPosition(position);
    cursor.setPosition(position + length, QTextCursor::KeepAnchor);
    return normalised(cursor.selectedText());
}

void DocumentMirror::onContentsChange(int position, int charsRemoved, int charsAdded) {
    const int oldLength = static_cast<int>(text_.size());
    const int newLength = document_->characterCount() - 1;
    // Qt 回報的範圍可能包含文件最後那個看不見的段落符號，先夾回實際長度
    // Qt's range may include the invisible paragraph separator at the end; clamp to the real length.
    const int start = std::clamp(position, 0, std::min(oldLength, newLength));
    const int removed = std::clamp(charsRemoved, 0, oldLength - start);
    const int added = std::clamp(charsAdded, 0, newLength - start);
    if (oldLength - removed + added != newLength) {
        resynchronise();
        return;
    }
    QString inserted = slice(start, added);
    if (removed == added && QStringView(text_).mid(start, removed) == inserted) {
        // 只有格式變了（例如語法上色），文字沒變
        // Only formatting changed (syntax colouring, say); the text did not.
        return;
    }
    DocumentChange change;
    change.position = start;
    change.removedText = text_.mid(start, removed);
    const QTextBlock block = document_->findBlock(start);
    change.start = {block.blockNumber(), start - block.position()};
    change.oldEnd = advancePoint(change.start, change.removedText);
    change.newEnd = advancePoint(change.start, inserted);
    change.insertedText = std::move(inserted);
    text_.replace(start, removed, change.insertedText);
    advanceRevision();
    emit changed(change);
}

}  // namespace je
