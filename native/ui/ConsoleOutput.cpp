#include "ui/ConsoleOutput.h"

#include "ui/Theme.h"

#include <QScrollBar>
#include <QTextBlock>
#include <QTextCursor>

namespace je {

namespace {

constexpr int kHistoryLines = 20000;
constexpr int kHistoryCharacters = 512 * 1024;
constexpr int kMaxLineCharacters = 16 * 1024;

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
        cursor.insertText(span.text, formatFor(span.style, span.error));
    }
    if (cursor.positionInBlock() > kMaxLineCharacters) {
        QTextCursor trim(cursor.block());
        int tail = cursor.position() - kMaxLineCharacters / 2;
        if (document()->characterAt(tail).isLowSurrogate()) {
            ++tail;
        }
        trim.setPosition(tail, QTextCursor::KeepAnchor);
        trim.insertText(QStringLiteral("…"));
    }
    if (document()->characterCount() > kHistoryCharacters) {
        QTextCursor trim(document());
        trim.setPosition(document()->findBlock(kHistoryCharacters / 4).position(), QTextCursor::KeepAnchor);
        trim.removeSelectedText();
    }
    cursor.endEditBlock();
    if (atBottom) {
        bar->setValue(bar->maximum());
    }
}

}  // namespace je
