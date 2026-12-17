#include "ui/UsageHighlighter.h"

#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/Theme.h"

#include <QPointer>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QTimer>

namespace je {

namespace {

// 本地比對最多標這麼多個，避免在很長的檔案裡做多餘的事 / At most this many local matches, so long files cost nothing extra.
constexpr int kMaxLocalMatches = 500;

}  // namespace

UsageHighlighter::UsageHighlighter(CodeEditor* editor, EditorLsp* lsp)
    : QObject(editor), editor_(editor), lsp_(lsp), timer_(new QTimer(this)) {
    timer_->setSingleShot(true);
    timer_->setInterval(kDelayMs);
    connect(timer_, &QTimer::timeout, this, &UsageHighlighter::update);
    connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, &UsageHighlighter::schedule);
    // 一打字就清掉，舊的位置已經不準 / Cleared on every edit: the old positions are stale.
    connect(editor_->document(), &QTextDocument::contentsChanged, this, [this] {
        ++revision_;
        show({});
    });
}

void UsageHighlighter::schedule() {
    timer_->start();
}

void UsageHighlighter::update() {
    const QTextCursor cursor = editor_->textCursor();
    const QString word = cursor.hasSelection() ? QString() : editor_->wordAt(cursor);
    if (word.isEmpty() || word.front().isDigit()) {
        show({});
        return;
    }
    const int revision = ++revision_;
    const QPointer<UsageHighlighter> self(this);
    const bool asked = lsp_ != nullptr && lsp_->requestDocumentHighlights(
                                              cursor.position(), [self, revision](const QList<LspRange>& ranges) {
                                                  if (self == nullptr || self->revision_ != revision) {
                                                      return;
                                                  }
                                                  QList<std::pair<int, int>> spans;
                                                  for (const LspRange& range : ranges) {
                                                      spans.append({self->editor_->positionAt(range.start),
                                                                    self->editor_->positionAt(range.end)});
                                                  }
                                                  self->show(spans);
                                              });
    if (!asked) {
        highlightLocally(word);
    }
}

void UsageHighlighter::highlightLocally(const QString& word) {
    // 只看畫面上看得到的那幾行 / Only the lines on screen are searched.
    const QTextBlock first = editor_->cursorForPosition(QPoint(0, 0)).block();
    const QTextCursor last = editor_->cursorForPosition(QPoint(0, editor_->viewport()->height()));
    const int from = first.position();
    const int to = last.block().position() + last.block().length();
    const QString text = editor_->currentText().mid(from, to - from);
    const QRegularExpression pattern(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(word)));
    QList<std::pair<int, int>> spans;
    for (QRegularExpressionMatchIterator it = pattern.globalMatch(text); it.hasNext() && spans.size() < kMaxLocalMatches;) {
        const QRegularExpressionMatch match = it.next();
        spans.append({from + static_cast<int>(match.capturedStart()), from + static_cast<int>(match.capturedEnd())});
    }
    // 只出現一次就不用標 / A single occurrence needs no marking.
    show(spans.size() > 1 ? spans : QList<std::pair<int, int>>());
}

void UsageHighlighter::show(const QList<std::pair<int, int>>& ranges) {
    QList<QTextEdit::ExtraSelection> selections;
    for (const auto& [start, end] : ranges) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(editor_->document());
        selection.cursor.setPosition(start);
        selection.cursor.setPosition(end, QTextCursor::KeepAnchor);
        selection.format.setBackground(currentTheme().matchingBracket);
        selections.append(selection);
    }
    editor_->setHighlightLayer(CodeEditor::HighlightLayer::Usages, selections);
}

}  // namespace je
