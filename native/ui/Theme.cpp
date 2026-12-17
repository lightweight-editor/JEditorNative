#include "ui/Theme.h"

#include <QApplication>
#include <QFontDatabase>
#include <QPalette>
#include <QStyleFactory>

namespace je {

namespace {

QTextCharFormat format(const QColor& color, bool bold = false, bool italic = false) {
    QTextCharFormat result;
    result.setForeground(color);
    if (bold) {
        result.setFontWeight(QFont::Bold);
    }
    result.setFontItalic(italic);
    return result;
}

void setToken(Theme& theme, TokenStyle style, const QTextCharFormat& value) {
    theme.tokens[static_cast<std::size_t>(style)] = value;
}

Theme makeDarkTheme() {
    Theme theme;
    theme.windowBackground = QColor(0x2b, 0x2d, 0x30);
    theme.panelBackground = QColor(0x2b, 0x2d, 0x30);
    theme.editorBackground = QColor(0x1e, 0x1f, 0x22);
    theme.foreground = QColor(0xbc, 0xbe, 0xc4);
    theme.mutedForeground = QColor(0x86, 0x8a, 0x91);
    theme.currentLine = QColor(0x26, 0x28, 0x2e);
    theme.selection = QColor(0x21, 0x42, 0x83);
    theme.lineNumber = QColor(0x4b, 0x50, 0x59);
    theme.lineNumberCurrent = QColor(0xa1, 0xa3, 0xab);
    theme.gutterBackground = QColor(0x1e, 0x1f, 0x22);
    theme.matchingBracket = QColor(0x43, 0x45, 0x4a);
    theme.searchHit = QColor(0x32, 0x59, 0x3d);
    theme.errorUnderline = QColor(0xf7, 0x54, 0x64);
    theme.warningUnderline = QColor(0xe0, 0xa9, 0x56);
    theme.infoUnderline = QColor(0x6a, 0x9f, 0xd8);
    theme.accent = QColor(0x35, 0x74, 0xf0);
    theme.breakpoint = QColor(0xdb, 0x5c, 0x5c);
    theme.executionLine = QColor(0x2d, 0x43, 0x6e);
    theme.vcsAdded = QColor(0x54, 0x91, 0x59);
    theme.vcsModified = QColor(0x37, 0x5f, 0xad);
    theme.vcsDeleted = QColor(0x86, 0x8a, 0x91);

    setToken(theme, TokenStyle::Keyword, format(QColor(0xcf, 0x8e, 0x6d)));
    setToken(theme, TokenStyle::String, format(QColor(0x6a, 0xab, 0x73)));
    setToken(theme, TokenStyle::Escape, format(QColor(0xcf, 0x8e, 0x6d)));
    setToken(theme, TokenStyle::Comment, format(QColor(0x7a, 0x7e, 0x85), false, true));
    setToken(theme, TokenStyle::Number, format(QColor(0x2a, 0xac, 0xb8)));
    setToken(theme, TokenStyle::Function, format(QColor(0x56, 0xa8, 0xf5)));
    setToken(theme, TokenStyle::FunctionBuiltin, format(QColor(0x87, 0x88, 0xc6)));
    setToken(theme, TokenStyle::Decorator, format(QColor(0xb3, 0xae, 0x60)));
    setToken(theme, TokenStyle::Constant, format(QColor(0xc7, 0x7d, 0xbb)));
    setToken(theme, TokenStyle::ConstantBuiltin, format(QColor(0xcf, 0x8e, 0x6d)));
    setToken(theme, TokenStyle::Type, format(QColor(0x2f, 0xba, 0xa3)));
    setToken(theme, TokenStyle::Property, format(QColor(0xc7, 0x7d, 0xbb)));
    setToken(theme, TokenStyle::Operator, format(QColor(0xbc, 0xbe, 0xc4)));
    setToken(theme, TokenStyle::VariableBuiltin, format(QColor(0x94, 0x55, 0x8d)));
    setToken(theme, TokenStyle::Variable, format(theme.foreground));
    setToken(theme, TokenStyle::Punctuation, format(QColor(0xcf, 0x8e, 0x6d)));
    return theme;
}

}  // namespace

const Theme& darkTheme() {
    static const Theme theme = makeDarkTheme();
    return theme;
}

QFont editorFont() {
    static const QStringList preferred = {"JetBrains Mono", "Cascadia Mono", "Consolas", "DejaVu Sans Mono", "Menlo"};
    const QStringList families = QFontDatabase::families();
    for (const QString& family : preferred) {
        if (families.contains(family)) {
            QFont font(family);
            font.setPointSize(11);
            font.setStyleHint(QFont::Monospace);
            return font;
        }
    }
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSize(11);
    return font;
}

void applyApplicationTheme(QApplication& app, const Theme& theme) {
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette palette;
    palette.setColor(QPalette::Window, theme.windowBackground);
    palette.setColor(QPalette::WindowText, theme.foreground);
    palette.setColor(QPalette::Base, theme.editorBackground);
    palette.setColor(QPalette::AlternateBase, theme.panelBackground);
    palette.setColor(QPalette::Text, theme.foreground);
    palette.setColor(QPalette::Button, theme.windowBackground);
    palette.setColor(QPalette::ButtonText, theme.foreground);
    palette.setColor(QPalette::Highlight, theme.selection);
    palette.setColor(QPalette::HighlightedText, theme.foreground);
    palette.setColor(QPalette::ToolTipBase, theme.panelBackground);
    palette.setColor(QPalette::ToolTipText, theme.foreground);
    palette.setColor(QPalette::PlaceholderText, theme.mutedForeground);
    palette.setColor(QPalette::Link, theme.accent);
    palette.setColor(QPalette::Disabled, QPalette::Text, theme.mutedForeground);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, theme.mutedForeground);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, theme.mutedForeground);
    app.setPalette(palette);
}

}  // namespace je
