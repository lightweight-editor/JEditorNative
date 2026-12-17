#include "ui/SignatureHelpPopup.h"
#include "ui/UiMetrics.h"

#include "ui/Theme.h"

#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kMargin = 4;
constexpr int kMaxDocumentationLength = 400;
constexpr int kMaxWidth = 700;

}  // namespace

SignatureHelpPopup::SignatureHelpPopup(QPlainTextEdit* editor)
    : QFrame(editor, Qt::ToolTip | Qt::FramelessWindowHint), editor_(editor), label_(new QLabel(this)) {
    setFrameShape(QFrame::Box);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    layout->addWidget(label_);
    label_->setTextFormat(Qt::RichText);
    label_->setWordWrap(true);
    label_->setMaximumWidth(scaled(kMaxWidth));
    label_->setFont(editor->font());
    // Esc 與失去焦點時收起，但不攔下按鍵 / Esc and losing focus close it, without eating the key.
    editor_->installEventFilter(this);
}

QString SignatureHelpPopup::formatSignature(const SignatureInfo& signature) {
    const QString& label = signature.label;
    if (signature.activeParameter < 0 || signature.activeParameter >= signature.parameters.size()) {
        return label.toHtmlEscaped();
    }
    const auto [start, end] = signature.parameters[signature.activeParameter];
    if (end <= start || end > label.size()) {
        return label.toHtmlEscaped();
    }
    return label.left(start).toHtmlEscaped() + QStringLiteral("<b>") + label.mid(start, end - start).toHtmlEscaped()
           + QStringLiteral("</b>") + label.mid(end).toHtmlEscaped();
}

void SignatureHelpPopup::showHelp(const SignatureHelpResult& help) {
    if (help.isEmpty()) {
        hide();
        return;
    }
    const SignatureInfo& signature = help.signatures[help.activeSignature];
    QString html = formatSignature(signature);
    if (!signature.documentation.isEmpty()) {
        const QString documentation = signature.documentation.left(kMaxDocumentationLength).trimmed();
        html += QStringLiteral("<br><span style=\"color:%1\">%2</span>")
                    .arg(darkTheme().mutedForeground.name(), documentation.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>")));
    }
    QPalette colours = palette();
    colours.setColor(QPalette::Window, darkTheme().panelBackground);
    colours.setColor(QPalette::WindowText, darkTheme().foreground);
    setPalette(colours);
    label_->setText(html);
    adjustSize();
    placeAtCaret();
    show();
}

void SignatureHelpPopup::placeAtCaret() {
    const QRect caret = editor_->cursorRect();
    const QPoint topLeft = editor_->viewport()->mapToGlobal(QPoint(caret.left(), caret.top()));
    move(topLeft.x(), topLeft.y() - height());
}

bool SignatureHelpPopup::eventFilter(QObject* watched, QEvent* event) {
    if (watched == editor_ && isVisible()) {
        if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            hide();
        } else if (event->type() == QEvent::FocusOut || event->type() == QEvent::Hide) {
            hide();
        }
    }
    return QFrame::eventFilter(watched, event);
}

}  // namespace je
