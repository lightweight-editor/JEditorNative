#include "ui/FindBar.h"

#include "core/TextSearch.h"
#include "ui/CodeEditor.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>

namespace je {

namespace {

std::optional<QRegularExpression> patternFrom(const QLineEdit* find, const QCheckBox* caseSensitive,
                                              const QCheckBox* wholeWord, const QCheckBox* regex) {
    SearchOptions options;
    options.text = find->text();
    options.caseSensitive = caseSensitive->isChecked();
    options.wholeWord = wholeWord->isChecked();
    options.regex = regex->isChecked();
    return buildSearchPattern(options, nullptr);
}

QToolButton* makeButton(const QString& text, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    return button;
}

}  // namespace

FindBar::FindBar(QWidget* parent)
    : QWidget(parent),
      find_(new QLineEdit(this)),
      replace_(new QLineEdit(this)),
      caseSensitive_(new QCheckBox(tr("Match case"), this)),
      wholeWord_(new QCheckBox(tr("Words"), this)),
      regex_(new QCheckBox(tr("Regex"), this)),
      count_(new QLabel(this)),
      replaceButton_(makeButton(tr("Replace"), this)),
      replaceAllButton_(makeButton(tr("Replace all"), this)) {
    find_->setPlaceholderText(tr("Find"));
    replace_->setPlaceholderText(tr("Replace"));
    QToolButton* previous = makeButton(QStringLiteral("↑"), this);
    QToolButton* next = makeButton(QStringLiteral("↓"), this);
    QToolButton* close = makeButton(QStringLiteral("✕"), this);
    auto* layout = new QGridLayout(this);
    layout->setContentsMargins(6, 3, 6, 3);
    layout->addWidget(find_, 0, 0);
    layout->addWidget(previous, 0, 1);
    layout->addWidget(next, 0, 2);
    layout->addWidget(caseSensitive_, 0, 3);
    layout->addWidget(wholeWord_, 0, 4);
    layout->addWidget(regex_, 0, 5);
    layout->addWidget(count_, 0, 6);
    layout->addWidget(close, 0, 7);
    layout->addWidget(replace_, 1, 0);
    layout->addWidget(replaceButton_, 1, 1, 1, 2);
    layout->addWidget(replaceAllButton_, 1, 3);
    layout->setColumnStretch(0, 1);
    connect(find_, &QLineEdit::textChanged, this, &FindBar::refreshMatches);
    connect(find_, &QLineEdit::returnPressed, this, [this] { findNext(false); });
    connect(replace_, &QLineEdit::returnPressed, this, &FindBar::replaceOne);
    for (QCheckBox* box : {caseSensitive_, wholeWord_, regex_}) {
        connect(box, &QCheckBox::toggled, this, &FindBar::refreshMatches);
    }
    connect(previous, &QToolButton::clicked, this, [this] { findNext(true); });
    connect(next, &QToolButton::clicked, this, [this] { findNext(false); });
    connect(close, &QToolButton::clicked, this, &FindBar::closeBar);
    connect(replaceButton_, &QToolButton::clicked, this, &FindBar::replaceOne);
    connect(replaceAllButton_, &QToolButton::clicked, this, &FindBar::replaceAll);
    hide();
}

void FindBar::setEditor(CodeEditor* editor) {
    if (editor_ != nullptr) {
        editor_->setSearchMatches({});
        editor_->disconnect(this);
    }
    editor_ = editor;
    if (editor_ != nullptr && isVisible()) {
        connect(editor_, &QPlainTextEdit::textChanged, this, &FindBar::refreshMatches);
        refreshMatches();
    }
}

void FindBar::showBar(bool withReplace) {
    replace_->setVisible(withReplace);
    replaceButton_->setVisible(withReplace);
    replaceAllButton_->setVisible(withReplace);
    if (editor_ != nullptr) {
        const QString selected = editor_->textCursor().selectedText();
        if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) {
            find_->setText(selected);
        }
        editor_->disconnect(this);
        connect(editor_, &QPlainTextEdit::textChanged, this, &FindBar::refreshMatches);
    }
    show();
    find_->setFocus();
    find_->selectAll();
    refreshMatches();
}

void FindBar::refreshMatches() {
    if (editor_ == nullptr || !isVisible()) {
        return;
    }
    const std::optional<QRegularExpression> pattern = patternFrom(find_, caseSensitive_, wholeWord_, regex_);
    if (!pattern) {
        editor_->setSearchMatches({});
        count_->setText(find_->text().isEmpty() ? QString() : tr("invalid"));
        return;
    }
    QList<QTextCursor> matches;
    QRegularExpressionMatchIterator it = pattern->globalMatch(editor_->currentText());
    while (it.hasNext() && matches.size() < kMaxHighlights) {
        const QRegularExpressionMatch match = it.next();
        if (match.capturedLength() == 0) {
            continue;
        }
        QTextCursor cursor(editor_->document());
        cursor.setPosition(static_cast<int>(match.capturedStart()));
        cursor.setPosition(static_cast<int>(match.capturedEnd()), QTextCursor::KeepAnchor);
        matches.append(cursor);
    }
    editor_->setSearchMatches(matches);
    count_->setText(tr("%n match(es)", nullptr, static_cast<int>(matches.size())));
}

void FindBar::findNext(bool backward) {
    if (editor_ == nullptr) {
        return;
    }
    const std::optional<QRegularExpression> pattern = patternFrom(find_, caseSensitive_, wholeWord_, regex_);
    if (!pattern) {
        return;
    }
    const QString& text = editor_->currentText();
    const QTextCursor cursor = editor_->textCursor();
    QRegularExpressionMatch found;
    if (backward) {
        // 往回找：取游標之前最後一個符合處，沒有就從結尾繞回來
        // Backwards: the last match before the cursor, wrapping around from the end.
        QRegularExpressionMatchIterator it = pattern->globalMatch(text);
        QRegularExpressionMatch last;
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            if (match.capturedLength() == 0) {
                continue;
            }
            if (match.capturedStart() < cursor.selectionStart()) {
                found = match;
            }
            last = match;
        }
        if (!found.hasMatch()) {
            found = last;
        }
    } else {
        found = pattern->match(text, cursor.selectionEnd());
        if (!found.hasMatch() || found.capturedLength() == 0) {
            found = pattern->match(text, 0);
        }
    }
    if (!found.hasMatch() || found.capturedLength() == 0) {
        return;
    }
    QTextCursor target(editor_->document());
    target.setPosition(static_cast<int>(found.capturedStart()));
    target.setPosition(static_cast<int>(found.capturedEnd()), QTextCursor::KeepAnchor);
    editor_->setTextCursor(target);
    editor_->centerCursor();
}

void FindBar::replaceOne() {
    if (editor_ == nullptr) {
        return;
    }
    const std::optional<QRegularExpression> pattern = patternFrom(find_, caseSensitive_, wholeWord_, regex_);
    if (!pattern) {
        return;
    }
    QTextCursor cursor = editor_->textCursor();
    const QString selected = cursor.selectedText();
    const QRegularExpressionMatch match = pattern->match(selected);
    if (cursor.hasSelection() && match.hasMatch() && match.capturedLength() == selected.size()) {
        QString replacement = selected;
        replacement.replace(*pattern, replace_->text());
        cursor.insertText(regex_->isChecked() ? replacement : replace_->text());
    }
    findNext(false);
}

void FindBar::replaceAll() {
    if (editor_ == nullptr) {
        return;
    }
    const std::optional<QRegularExpression> pattern = patternFrom(find_, caseSensitive_, wholeWord_, regex_);
    if (!pattern) {
        return;
    }
    QString text = editor_->currentText();
    if (regex_->isChecked()) {
        text.replace(*pattern, replace_->text());
    } else {
        // 不是正規表示式時，取代文字裡的 \1 之類要照字面放進去
        // Without regex, a \1 in the replacement must go in literally.
        QString result;
        qsizetype last = 0;
        QRegularExpressionMatchIterator it = pattern->globalMatch(text);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            result += QStringView(text).mid(last, match.capturedStart() - last);
            result += replace_->text();
            last = match.capturedEnd();
        }
        result += QStringView(text).mid(last);
        text = result;
    }
    editor_->replaceAllText(text);
}

void FindBar::closeBar() {
    if (editor_ != nullptr) {
        editor_->setSearchMatches({});
        editor_->disconnect(this);
        editor_->setFocus();
    }
    hide();
}

void FindBar::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        closeBar();
        return;
    }
    if (event->key() == Qt::Key_F3) {
        findNext((event->modifiers() & Qt::ShiftModifier) != 0);
        return;
    }
    QWidget::keyPressEvent(event);
}

}  // namespace je
