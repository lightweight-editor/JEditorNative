#include "ui/FragmentEditor.h"

#include "core/LanguageRegistry.h"
#include "syntax/DocumentMirror.h"
#include "syntax/LanguageInjection.h"
#include "ui/CodeEditor.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr int kPreviewDelayMs = 150;
constexpr int kMaxPreviewTokens = 512;
constexpr int kWindowWidth = 660;
constexpr int kWindowHeight = 400;

QString displayLanguage(const QString& language) {
    if (language == "regex") {
        return QCoreApplication::translate("FragmentEditor", "Regular expression");
    }
    const auto* definition = LanguageRegistry::instance().byId(language);
    return definition ? definition->name : language.toUpper();
}

}  // namespace

QList<QTextEdit::ExtraSelection> tokenSelections(QTextDocument* document, const QList<HighlightSpan>& tokens) {
    QList<QTextEdit::ExtraSelection> selections;
    selections.reserve(tokens.size());
    const auto& formats = currentTheme().tokens;
    for (const auto& span : tokens) {
        QTextCursor cursor(document);
        cursor.setPosition(span.start);
        cursor.setPosition(span.end, QTextCursor::KeepAnchor);
        selections.append({cursor, formats[static_cast<size_t>(span.style)]});
    }
    return selections;
}

QString FragmentEditor::actionTitle(const EmbeddedCode& fragment) {
    return fragment.language.isEmpty() ? tr("Inject Language…") : tr("Edit Injected %1…").arg(displayLanguage(fragment.language));
}

FragmentEditor::FragmentEditor(CodeEditor* view, const EmbeddedCode& fragment)
    : QDialog(view), host_(view), revision_(view->textRevision()), path_(view->filePath()), language_(view->languageId()),
      fragment_(fragment), languages_(new QComboBox(this)), editor_(new QPlainTextEdit(this)),
      mirror_(new DocumentMirror(editor_->document(), this)), status_(new QLabel(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Edit Injected Code"));
    resize(scaled(kWindowWidth), scaled(kWindowHeight));
    auto* layout = new QVBoxLayout(this);
    populateLanguages();
    layout->addWidget(languages_);
    editor_->setFont(view->font());
    editor_->setPalette(view->palette());
    editor_->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor_->setTabStopDistance(view->tabStopDistance());
    editor_->setPlainText(fragment.text);
    layout->addWidget(editor_, 1);
    status_->setObjectName("fragmentStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    apply_ = buttons->button(QDialogButtonBox::Ok);
    apply_->setText(tr("Apply"));
    apply_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &FragmentEditor::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    delay_.setInterval(kPreviewDelayMs);
    delay_.setSingleShot(true);
    connect(&delay_, &QTimer::timeout, this, &FragmentEditor::preview);
    connect(&worker_, &QFutureWatcherBase::finished, this, &FragmentEditor::display);
    connect(mirror_, &DocumentMirror::changed, this, &FragmentEditor::schedule);
    connect(mirror_, &DocumentMirror::reset, this, &FragmentEditor::schedule);
    connect(languages_, &QComboBox::currentIndexChanged, this, &FragmentEditor::schedule);
    auto* owner = view->isSecondaryView() ? view->primaryEditor() : view;
    connect(owner->mirror(), &DocumentMirror::changed, this, &FragmentEditor::invalidate);
    connect(owner->mirror(), &DocumentMirror::reset, this, &FragmentEditor::invalidate);
    connect(owner, &CodeEditor::pathChanged, this, &FragmentEditor::invalidate);
    connect(owner, &CodeEditor::saved, this, &FragmentEditor::invalidate);
    connect(owner, &CodeEditor::languageChanged, this, &FragmentEditor::invalidate);
    editor_->setFocus();
    if (mirror_->text() != fragment_.text) {
        editor_->setReadOnly(true);
        languages_->setEnabled(false);
        apply_->setEnabled(false);
        status_->setText(tr("Edit this string in the source to preserve its line endings."));
        return;
    }
    schedule();
}

void FragmentEditor::populateLanguages() {
    languages_->setAccessibleName(tr("Language"));
    if (!fragment_.language.isEmpty()) {
        languages_->addItem(displayLanguage(fragment_.language), fragment_.language);
        languages_->setEnabled(false);
        return;
    }
    // 常用的三種放最前面，接著是外掛提供、能上色的其他語言（依名稱排序）
    // The three common ones first, then every other plugin language that can be highlighted, by name.
    const QStringList common{QStringLiteral("sql"), QStringLiteral("json"), QStringLiteral("regex")};
    for (const auto& id : common) {
        languages_->addItem(displayLanguage(id), id);
    }
    QList<const LanguageDefinition*> others;
    for (const auto& definition : LanguageRegistry::instance().languages()) {
        const bool highlighted = !definition.highlight.isEmpty() || definition.id == QStringLiteral("python");
        if (highlighted && !common.contains(definition.id)) {
            others.append(&definition);
        }
    }
    std::sort(others.begin(), others.end(), [](const LanguageDefinition* left, const LanguageDefinition* right) {
        return QString::localeAwareCompare(left->name, right->name) < 0;
    });
    if (!others.isEmpty()) {
        languages_->insertSeparator(languages_->count());
    }
    for (const auto* definition : std::as_const(others)) {
        languages_->addItem(definition->name.isEmpty() ? definition->id : definition->name, definition->id);
    }
}

bool FragmentEditor::stale() const {
    return host_->textRevision() != revision_ || host_->filePath() != path_ || host_->languageId() != language_
           || host_->isReadOnly();
}

void FragmentEditor::invalidate() {
    if (stale()) {
        delay_.stop();
        apply_->setEnabled(false);
        status_->setText(tr("The source changed. Reopen the fragment to apply changes."));
    }
}

void FragmentEditor::schedule() {
    if (stale()) {
        invalidate();
        return;
    }
    apply_->setEnabled(false);
    status_->setText(tr("Checking…"));
    if (!worker_.isRunning()) {
        delay_.start();
    }
}

void FragmentEditor::preview() {
    auto fragment = fragment_;
    fragment.language = languages_->currentData().toString();
    const auto languages = LanguageRegistry::instance().languages();
    worker_.setFuture(QtConcurrent::run([fragment, languages, text = mirror_->text(), revision = mirror_->revision()] {
        EmbeddedLanguages syntax(languages);
        return Preview{revision, fragment.language, encodeFragment(fragment, text),
                       syntax.highlight(fragment.language, text, kMaxPreviewTokens)};
    }));
}

void FragmentEditor::display() {
    if (stale()) {
        invalidate();
        return;
    }
    result_ = worker_.result();
    if (result_.revision != mirror_->revision() || result_.language != languages_->currentData().toString()) {
        schedule();
        return;
    }
    editor_->setExtraSelections(tokenSelections(editor_->document(), result_.tokens));
    apply_->setEnabled(result_.edit.error.isEmpty() && mirror_->text() != fragment_.text);
    status_->setText(result_.edit.error.isEmpty() ? tr("Press Ctrl+Enter to apply changes") : result_.edit.error);
}

void FragmentEditor::accept() {
    if (stale() || !apply_->isEnabled() || result_.revision != mirror_->revision()
        || result_.language != languages_->currentData().toString()) {
        invalidate();
        return;
    }
    QTextCursor cursor(host_->document());
    cursor.setPosition(fragment_.start);
    cursor.setPosition(fragment_.end, QTextCursor::KeepAnchor);
    cursor.insertText(result_.edit.replacement);
    host_->setTextCursor(cursor);
    QDialog::accept();
}

}  // namespace je
