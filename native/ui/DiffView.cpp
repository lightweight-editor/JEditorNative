#include "ui/DiffView.h"
#include "ui/UiMetrics.h"

#include "ui/Theme.h"

#include "core/GitParse.h"

#include <QDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSplitter>
#include <QSyntaxHighlighter>
#include <QTabWidget>
#include <QTextBlock>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kWindowWidth = 900;
constexpr int kWindowHeight = 600;
constexpr int kMaxDifferences = 20000;

/// 依行首字元上色：+ 新增、- 刪除、@@ 區段標頭、diff／index 等檔頭 / Colour by the first characters.
class DiffHighlighter : public QSyntaxHighlighter {
public:
    explicit DiffHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) {
        const Theme& theme = currentTheme();
        added_.setForeground(theme.vcsAdded.lighter());
        removed_.setForeground(theme.errorUnderline);
        hunk_.setForeground(theme.infoUnderline);
        header_.setForeground(theme.mutedForeground);
        header_.setFontWeight(QFont::Bold);
    }

protected:
    void highlightBlock(const QString& text) override {
        const QTextCharFormat* format = nullptr;
        if (text.startsWith(QStringLiteral("+++")) || text.startsWith(QStringLiteral("---"))
            || text.startsWith(QStringLiteral("diff ")) || text.startsWith(QStringLiteral("index "))) {
            format = &header_;
        } else if (text.startsWith(QStringLiteral("@@"))) {
            format = &hunk_;
        } else if (text.startsWith(u'+')) {
            format = &added_;
        } else if (text.startsWith(u'-')) {
            format = &removed_;
        }
        if (format != nullptr) {
            setFormat(0, static_cast<int>(text.size()), *format);
        }
    }

private:
    QTextCharFormat added_;
    QTextCharFormat removed_;
    QTextCharFormat hunk_;
    QTextCharFormat header_;
};

QPlainTextEdit* readOnlyView(QWidget* parent) {
    auto* view = new QPlainTextEdit(parent);
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setFont(editorFont());
    return view;
}

// 一欄的文字（含行號）與要上色的列 / One column's text, with line numbers, and the rows to colour.
void fillColumn(QPlainTextEdit* view, const QList<SideBySideRow>& rows, bool left) {
    const Theme& theme = currentTheme();
    const int digits = static_cast<int>(QString::number(rows.size()).size());
    QStringList lines;
    lines.reserve(rows.size());
    for (const SideBySideRow& row : rows) {
        const int number = left ? row.leftLine : row.rightLine;
        const QString prefix = number >= 0 ? QStringLiteral("%1 ").arg(number + 1, digits) : QString(digits + 1, u' ');
        lines.append(prefix + (left ? row.left : row.right));
    }
    view->setPlainText(lines.join(u'\n'));
    QList<QTextEdit::ExtraSelection> selections;
    for (int i = 0; i < rows.size(); ++i) {
        const SideBySideRow::Kind kind = rows[i].kind;
        if (kind == SideBySideRow::Kind::Same) {
            continue;
        }
        QColor colour = kind == SideBySideRow::Kind::Changed ? theme.vcsModified
                        : kind == SideBySideRow::Kind::Added ? theme.vcsAdded
                                                             : theme.vcsDeleted;
        constexpr int kHighlightAlpha = 70;
        colour.setAlpha(kHighlightAlpha);
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(view->document()->findBlockByNumber(i));
        selection.format.setBackground(colour);
        selection.format.setProperty(QTextFormat::FullWidthSelection, true);
        selections.append(selection);
    }
    view->setExtraSelections(selections);
}

QWidget* titledColumn(QWidget* parent, const QString& title, QPlainTextEdit* view) {
    auto* column = new QWidget(parent);
    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(new QLabel(title, column));
    layout->addWidget(view, 1);
    return column;
}

QWidget* sideBySidePage(QWidget* parent, const QString& leftTitle, const QString& leftText, const QString& rightTitle,
                        const QString& rightText) {
    const QStringList base = leftText.split(u'\n');
    const QStringList current = rightText.split(u'\n');
    const QList<SideBySideRow> rows = alignSideBySide(base, current, diffHunks(base, current, kMaxDifferences));
    auto* splitter = new QSplitter(parent);
    QPlainTextEdit* left = readOnlyView(splitter);
    QPlainTextEdit* right = readOnlyView(splitter);
    fillColumn(left, rows, true);
    fillColumn(right, rows, false);
    splitter->addWidget(titledColumn(splitter, leftTitle, left));
    splitter->addWidget(titledColumn(splitter, rightTitle, right));
    // 兩欄的列一一對齊，所以直接同步捲軸數值 / The rows line up one to one, so the scroll values are simply mirrored.
    for (QScrollBar* bar : {left->verticalScrollBar(), left->horizontalScrollBar()}) {
        QScrollBar* other = bar->orientation() == Qt::Vertical ? right->verticalScrollBar() : right->horizontalScrollBar();
        QObject::connect(bar, &QScrollBar::valueChanged, other, &QScrollBar::setValue);
        QObject::connect(other, &QScrollBar::valueChanged, bar, &QScrollBar::setValue);
    }
    return splitter;
}

}  // namespace

void showSideBySideDiff(QWidget* parent, const QString& title, const QString& leftTitle, const QString& leftText,
                        const QString& rightTitle, const QString& rightText, const QString& unifiedText) {
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->resize(scaled(kWindowWidth), scaled(kWindowHeight));
    auto* tabs = new QTabWidget(dialog);
    tabs->setDocumentMode(true);
    tabs->addTab(sideBySidePage(tabs, leftTitle, leftText, rightTitle, rightText), QObject::tr("Side by Side"));
    if (!unifiedText.isEmpty()) {
        QPlainTextEdit* unified = readOnlyView(tabs);
        new DiffHighlighter(unified->document());
        unified->setPlainText(unifiedText);
        tabs->addTab(unified, QObject::tr("Unified"));
    }
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tabs);
    dialog->show();
}

void showDiffWindow(QWidget* parent, const QString& title, const QString& diffText) {
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->resize(scaled(kWindowWidth), scaled(kWindowHeight));
    auto* view = new QPlainTextEdit(dialog);
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setFont(editorFont());
    new DiffHighlighter(view->document());
    view->setPlainText(diffText.isEmpty() ? QObject::tr("No changes") : diffText);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(view);
    dialog->show();
}

}  // namespace je
