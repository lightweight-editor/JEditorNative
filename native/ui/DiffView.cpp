#include "ui/DiffView.h"

#include "ui/Theme.h"

#include <QDialog>
#include <QPlainTextEdit>
#include <QSyntaxHighlighter>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kWindowWidth = 900;
constexpr int kWindowHeight = 600;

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

}  // namespace

void showDiffWindow(QWidget* parent, const QString& title, const QString& diffText) {
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->resize(kWindowWidth, kWindowHeight);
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
