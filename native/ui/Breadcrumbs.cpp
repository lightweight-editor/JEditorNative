#include "ui/Breadcrumbs.h"

#include "ui/CodeEditor.h"
#include "ui/EditorScopes.h"
#include "ui/Theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QTimer>

namespace je {

namespace {

constexpr int kRefreshDelayMs = 150;
constexpr int kVerticalPadding = 6;
constexpr int kHorizontalPadding = 8;
constexpr int kSeparatorGap = 6;
const QString kSeparator = QStringLiteral("›");

}  // namespace

Breadcrumbs::Breadcrumbs(CodeEditor* editor) : QWidget(editor), editor_(editor), timer_(new QTimer(this)) {
    setCursor(Qt::PointingHandCursor);
    timer_->setSingleShot(true);
    timer_->setInterval(kRefreshDelayMs);
    connect(timer_, &QTimer::timeout, this, &Breadcrumbs::refreshNow);
    connect(editor_, &QPlainTextEdit::cursorPositionChanged, timer_, qOverload<>(&QTimer::start));
    connect(editor_->document(), &QTextDocument::contentsChanged, timer_, qOverload<>(&QTimer::start));
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, qOverload<>(&QWidget::update));
}

QSize Breadcrumbs::sizeHint() const {
    return {0, fontMetrics().height() + kVerticalPadding};
}

void Breadcrumbs::refreshNow() {
    QList<ScopeHeader> chain = editorScopeChain(editor_, editor_->textCursor().blockNumber());
    if (chain.size() != chain_.size()
        || !std::equal(chain.cbegin(), chain.cend(), chain_.cbegin(),
                       [](const ScopeHeader& a, const ScopeHeader& b) { return a.line == b.line && a.name == b.name; })) {
        chain_ = std::move(chain);
        update();
    }
}

void Breadcrumbs::paintEvent(QPaintEvent*) {
    const Theme& theme = currentTheme();
    QPainter painter(this);
    painter.fillRect(rect(), theme.gutterBackground);
    painter.setPen(theme.mutedForeground);
    painter.drawLine(rect().topLeft(), rect().topRight());
    boxes_.clear();
    int x = kHorizontalPadding;
    const int separatorWidth = fontMetrics().horizontalAdvance(kSeparator);
    for (qsizetype i = 0; i < chain_.size(); ++i) {
        const QString label = scopeLabel(chain_[i]);
        const QRect box(x, 0, fontMetrics().horizontalAdvance(label), height());
        painter.setPen(i + 1 == chain_.size() ? theme.foreground : theme.mutedForeground);
        painter.drawText(box, Qt::AlignVCenter | Qt::AlignLeft, label);
        boxes_.append(box);
        x = box.right() + kSeparatorGap;
        if (i + 1 < chain_.size()) {
            painter.setPen(theme.mutedForeground);
            painter.drawText(QRect(x, 0, separatorWidth, height()), Qt::AlignCenter, kSeparator);
            x += separatorWidth + kSeparatorGap;
        }
    }
}

void Breadcrumbs::mousePressEvent(QMouseEvent* event) {
    for (qsizetype i = 0; i < boxes_.size(); ++i) {
        if (boxes_[i].contains(event->position().toPoint())) {
            editor_->goTo({chain_[i].line, 0});
            return;
        }
    }
}

}  // namespace je
