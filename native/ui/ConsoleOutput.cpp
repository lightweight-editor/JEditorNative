#include "ui/ConsoleOutput.h"

#include "ui/Theme.h"

#include <QScrollBar>
#include <QTextBlock>
#include <QTextCursor>

#include <algorithm>

namespace je {

namespace {

constexpr int kHistoryCharacters = 512 * 1024;
constexpr int kMaxLineCharacters = 16 * 1024;
constexpr qsizetype kPieceCharacters = kMaxLineCharacters / 4;

QColor ansiColour(int value) {
    const unsigned int rgb = (value & AnsiStyle::kRgbFlag) != 0 ? static_cast<unsigned int>(value) & 0xffffffU
                                                                : AnsiParser::paletteRgb(value);
    return QColor::fromRgb(rgb);
}

QTextCharFormat formatFor(const AnsiStyle& style, bool error) {
    const Theme& theme = currentTheme();
    QTextCharFormat format;
    QColor foreground = style.foreground >= 0 ? ansiColour(style.foreground) : (error ? theme.errorUnderline : theme.foreground);
    QColor background = style.background >= 0 ? ansiColour(style.background) : QColor();
    if (style.inverse) {
        std::swap(foreground, background);
        if (!foreground.isValid()) {
            foreground = theme.editorBackground;
        }
    }
    format.setForeground(foreground);
    if (background.isValid()) {
        format.setBackground(background);
    }
    if (style.bold) {
        format.setFontWeight(QFont::Bold);
    }
    format.setFontItalic(style.italic);
    format.setFontUnderline(style.underline);
    return format;
}

void trimLine(const QTextCursor& cursor) {
    QTextCursor trim(cursor.block());
    int tail = cursor.position() - kMaxLineCharacters / 2;
    if (cursor.document()->characterAt(tail).isLowSurrogate()) {
        ++tail;
    }
    trim.setPosition(tail, QTextCursor::KeepAnchor);
    trim.insertText(QStringLiteral("…"));
}

void insertText(QTextCursor& cursor, const QString& text, const QTextCharFormat& format) {
    if (cursor.positionInBlock() + text.size() <= kMaxLineCharacters) {
        cursor.insertText(text, format);
        return;
    }
    // 插入換行之後就找不到剛才那個超長行了，所以先檢查跨批次接上的第一行。
    // Check the line carried over from the previous batch before a newline moves the cursor past it.
    QStringView remaining(text);
    if (remaining.size() > kHistoryCharacters) {
        remaining = remaining.right(kHistoryCharacters / 2);
        if (remaining.front().isLowSurrogate()) {
            remaining = remaining.sliced(1);
        }
    }
    while (!remaining.isEmpty()) {
        auto size = std::min(remaining.size(), kPieceCharacters);
        if (size < remaining.size() && remaining.at(size).isLowSurrogate() && remaining.at(size - 1).isHighSurrogate()) {
            --size;
        }
        const auto piece = remaining.first(size);
        if (cursor.positionInBlock() + size > kMaxLineCharacters) {
            const auto newline = piece.indexOf(u'\n');
            if (newline < 0 || cursor.positionInBlock() + newline > kMaxLineCharacters) {
                trimLine(cursor);
            }
        }
        cursor.insertText(piece.toString(), format);
        remaining = remaining.sliced(size);
    }
}

}  // namespace

ConsoleOutput::ConsoleOutput(QWidget* parent) : QPlainTextEdit(parent) {
    setReadOnly(true);
    setFont(editorFont());
    setMaximumBlockCount(kHistoryLines);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, [this] { setFont(editorFont()); });
}

void ConsoleOutput::appendText(const QString& text, bool error) {
    appendBatch({{text, {}, error, false}}, false);
}

void ConsoleOutput::appendBatch(const QList<ConsoleSpan>& spans, bool truncated) {
    QScrollBar* bar = verticalScrollBar();
    const bool atBottom = bar->value() == bar->maximum();
    QTextCursor cursor(document());
    cursor.movePosition(QTextCursor::End);
    cursor.beginEditBlock();
    if (truncated) {
        cursor.insertText(tr("\n… output skipped while catching up …\n"), formatFor({}, true));
    }
    for (const auto& span : spans) {
        if (span.replaceLine) {
            cursor.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        }
        insertText(cursor, span.text, formatFor(span.style, span.error));
    }
    if (document()->characterCount() > kHistoryCharacters) {
        QTextCursor trim(document());
        const int start = document()->characterCount() - kHistoryCharacters * 3 / 4;
        trim.setPosition(document()->findBlock(start).position(), QTextCursor::KeepAnchor);
        trim.removeSelectedText();
    }
    cursor.endEditBlock();
    if (atBottom) {
        bar->setValue(bar->maximum());
    }
}

}  // namespace je
