#include "ui/MarkdownPane.h"

#include "core/BackgroundTasks.h"
#include "core/Settings.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"

#include <QAbstractTextDocumentLayout>
#include <QButtonGroup>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QScrollBar>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kRefreshDelayMs = 300;
constexpr int kPreviewIdleMs = 10000;
constexpr char kLayoutKey[] = "markdown/layout";
constexpr int kHeaderMargin = 2;

QString layoutName(MarkdownPane::ViewLayout layout) {
    switch (layout) {
    case MarkdownPane::ViewLayout::EditorOnly:
        return QStringLiteral("editor");
    case MarkdownPane::ViewLayout::PreviewOnly:
        return QStringLiteral("preview");
    case MarkdownPane::ViewLayout::Split:
        break;
    }
    return QStringLiteral("split");
}

}  // namespace

MarkdownPane::MarkdownPane(CodeEditor* editor, QWidget* parent)
    : QWidget(parent), editor_(editor), splitter_(new QSplitter(Qt::Horizontal, this)), refreshTimer_(new QTimer(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createHeader());
    layout->addWidget(splitter_, 1);
    splitter_->addWidget(editor_);
    splitter_->setChildrenCollapsible(false);
    setFocusProxy(editor_);
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(kRefreshDelayMs);
    connect(refreshTimer_, &QTimer::timeout, this, &MarkdownPane::refreshPreview);
    connect(editor_->mirror(), &DocumentMirror::changed, this, &MarkdownPane::scheduleRefresh);
    connect(editor_->mirror(), &DocumentMirror::reset, this, &MarkdownPane::scheduleRefresh);
    connect(editor_, &CodeEditor::pathChanged, this, &MarkdownPane::scheduleRefresh);
    connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, &MarkdownPane::syncScroll);
    connect(editor_, &CodeEditor::largeFileModeEntered, this, [this] {
        refreshTimer_->stop();
        layout_ = ViewLayout::EditorOnly;
        if (preview_) {
            preview_->hide();
            clearPreview();
        }
        editor_->show();
        setFocusProxy(editor_);
        buttons_->button(static_cast<int>(layout_))->setChecked(true);
        for (auto* button : buttons_->buttons()) {
            button->setEnabled(false);
        }
    });
    setViewLayout(defaultLayout());
}

QWidget* MarkdownPane::createHeader() {
    auto* header = new QWidget(this);
    auto* row = new QHBoxLayout(header);
    row->setContentsMargins(kHeaderMargin, 0, kHeaderMargin, 0);
    row->addStretch(1);
    buttons_ = new QButtonGroup(this);
    const auto add = [this, header, row](const QString& text, const QString& tip, ViewLayout layout) {
        auto* button = new QToolButton(header);
        button->setText(text);
        button->setToolTip(tip);
        button->setCheckable(true);
        button->setAutoRaise(true);
        buttons_->addButton(button, static_cast<int>(layout));
        row->addWidget(button);
    };
    add(tr("Editor"), tr("Editor only"), ViewLayout::EditorOnly);
    add(tr("Split"), tr("Editor and preview"), ViewLayout::Split);
    add(tr("Preview"), tr("Preview only"), ViewLayout::PreviewOnly);
    connect(buttons_, &QButtonGroup::idClicked, this, [this](int id) {
        setViewLayout(static_cast<ViewLayout>(id));
        // 使用者選的版面成為之後新分頁的預設 / The chosen layout becomes the default for new tabs.
        openSettings()->setValue(QLatin1StringView(kLayoutKey), layoutName(layout_));
    });
    return header;
}

MarkdownPane::ViewLayout MarkdownPane::defaultLayout() {
    const QString name = openSettings()->value(QLatin1StringView(kLayoutKey)).toString();
    if (name == QStringLiteral("editor")) {
        return ViewLayout::EditorOnly;
    }
    return name == QStringLiteral("preview") ? ViewLayout::PreviewOnly : ViewLayout::Split;
}

void MarkdownPane::togglePreview() {
    if (layout_ == ViewLayout::PreviewOnly) {
        setViewLayout(previousLayout_);
    } else {
        previousLayout_ = layout_;
        setViewLayout(ViewLayout::PreviewOnly);
    }
}

void MarkdownPane::setViewLayout(ViewLayout layout) {
    if (editor_->isLargeFile()) {
        return;
    }
    layout_ = layout;
    if (layout != ViewLayout::EditorOnly) {
        ensurePreview();
        preview_->show();
        if (previewStale_) {
            QTimer::singleShot(0, this, &MarkdownPane::refreshPreview);
        }
    } else if (preview_ != nullptr) {
        preview_->hide();
    }
    editor_->setVisible(layout != ViewLayout::PreviewOnly);
    if (QAbstractButton* button = buttons_->button(static_cast<int>(layout))) {
        button->setChecked(true);
    }
    (layout == ViewLayout::PreviewOnly ? static_cast<QWidget*>(preview_) : editor_)->setFocus();
    setFocusProxy(layout == ViewLayout::PreviewOnly ? static_cast<QWidget*>(preview_) : editor_);
}

void MarkdownPane::ensurePreview() {
    if (preview_ != nullptr) {
        return;
    }
    preview_ = new QTextBrowser(splitter_);
    preview_->setOpenLinks(false);
    preview_->setFrameShape(QFrame::NoFrame);
    connect(preview_, &QTextBrowser::anchorClicked, this, &MarkdownPane::openLink);
    // 分頁切到前面時才補上落後的預覽 / A preview that fell behind catches up when its tab comes forward.
    releaseTimer_ = new QTimer(this);
    releaseTimer_->setSingleShot(true);
    connect(releaseTimer_, &QTimer::timeout, this, &MarkdownPane::clearPreview);
    preview_->installEventFilter(this);
    preview_->viewport()->installEventFilter(this);
    splitter_->addWidget(preview_);
    splitter_->setSizes({splitter_->width() / 2, splitter_->width() / 2});
}

void MarkdownPane::scheduleRefresh() {
    previewStale_ = true;
    if (cancel_) {
        cancel_->store(true);
    }
    if (preview_ && preview_->isVisible()) {
        refreshTimer_->start();
    }
}

void MarkdownPane::clearPreview() {
    if (!preview_ || preview_->isVisible()) {
        return;
    }
    previewStale_ = true;
    if (rendered_) {
        preview_->setDocument(new QTextDocument(preview_));
        rendered_.clear();
    }
}

void MarkdownPane::refreshPreview() {
    if (editor_->isLargeFile() || !preview_ || !preview_->isVisible() || !previewStale_ || cancel_) {
        return;
    }
    previewStale_ = false;
    refreshTimer_->stop();
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    cancel_ = cancel;
    int width = preview_->viewport()->width();
    const auto estimatedHeight = qint64(editor_->blockCount()) * preview_->fontMetrics().lineSpacing();
    if (!rendered_ && !preview_->verticalScrollBar()->isVisible() && estimatedHeight > preview_->viewport()->height()) {
        width -= preview_->verticalScrollBar()->sizeHint().width();
    }
    const MarkdownSnapshot input{editor_->currentText(), editor_->filePath(), preview_->font(), width};
    auto* watcher = new QFutureWatcher<RenderedDocument>(this);
    connect(watcher, &QObject::destroyed, [cancel] { cancel->store(true); });
    BackgroundTasks::instance().watch(watcher, tr("Rendering %1…").arg(editor_->displayName()), [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel] {
        watcher->deleteLater();
        cancel_.reset();
        if (!cancel->load() && preview_->isVisible() && !editor_->isLargeFile()) {
            showDocument(watcher->result());
        }
        // 連續輸入只留下最新版本，任何時候每個分頁最多一份工作快照。
        // Coalesce edits into the newest version. Keep at most one pending snapshot per tab.
        if (previewStale_ && !refreshTimer_->isActive()) {
            refreshPreview();
        }
    });
    watcher->setFuture(QtConcurrent::run(previewWorkers(), [input, cancel, gui = thread()] {
        return renderMarkdown(input, gui, *cancel);
    }));
}

void MarkdownPane::showDocument(const RenderedDocument& document) {
    if (!document) {
        return;
    }
    const int revision = editor_->textRevision();
    const bool sameText = rendered_ && renderedRevision_ == revision;
    const QTextCursor before = preview_->textCursor();
    auto* bar = preview_->verticalScrollBar();
    const int scroll = bar->value();
    const bool atEnd = scroll > 0 && scroll == bar->maximum();
    const auto first = preview_->cursorForPosition(QPoint(0, 0)).block();
    const int offset = first.isValid() ? scroll - qRound(first.document()->documentLayout()->blockBoundingRect(first).top()) : 0;
    // 設定文件時捲軸可能改變可用寬度。切換完成才接受下一次寬度更新。
    // Scrollbars can resize the viewport during installation. Observe width changes only after the swap.
    const auto previous = std::move(rendered_);
    preview_->setDocument(document.get());
    rendered_ = document;
    renderedRevision_ = revision;
    if (sameText && before.hasSelection() && before.selectionEnd() < document->characterCount()) {
        QTextCursor selection(document.get());
        selection.setPosition(before.anchor());
        selection.setPosition(before.position(), QTextCursor::KeepAnchor);
        preview_->setTextCursor(selection);
    }
    int next = scroll;
    if (sameText && first.isValid()) {
        const auto block = document->findBlock(first.position());
        if (block.isValid()) {
            next = qRound(document->documentLayout()->blockBoundingRect(block).top()) + offset;
        }
    }
    bar->setValue(sameText && atEnd ? bar->maximum() : next);
    const int width = document->property("layoutWidth").toInt();
    if (width > 0 && width != preview_->viewport()->width()) {
        scheduleRefresh();
    }
}

void MarkdownPane::syncScroll() {
    if (preview_ == nullptr || !preview_->isVisible() || !editor_->isVisible()) {
        return;
    }
    // 依游標在文件中的比例捲動預覽：不精確，但不必解析 Markdown 與畫面的對應
    // Scroll the preview by the caret's share of the document: rough, but needs no mapping between
    // the Markdown source and the rendered layout.
    const int lines = std::max(1, editor_->blockCount() - 1);
    const double share = static_cast<double>(editor_->textCursor().blockNumber()) / lines;
    QScrollBar* bar = preview_->verticalScrollBar();
    bar->setValue(static_cast<int>(share * bar->maximum()));
}

void MarkdownPane::openLink(const QUrl& url) {
    if (url.isRelative() && url.path().isEmpty() && url.hasFragment()) {
        preview_->scrollToAnchor(url.fragment());
        return;
    }
    const QUrl resolved = preview_->document()->baseUrl().resolved(url);
    if (resolved.isLocalFile() && resolved.host().isEmpty()) {
        const QString path = resolved.toLocalFile();
        const auto source = editor_->filePath();
        auto* watcher = new QFutureWatcher<bool>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, path, source] {
            watcher->deleteLater();
            if (watcher->result() && editor_->filePath() == source) {
                emit fileLinkActivated(path);
            }
        });
        watcher->setFuture(QtConcurrent::run([path] { return QFileInfo(path).isFile(); }));
    } else if (resolved.scheme() == "https" || resolved.scheme() == "http" || resolved.scheme() == "mailto") {
        QDesktopServices::openUrl(resolved);
    }
}

bool MarkdownPane::eventFilter(QObject* watched, QEvent* event) {
    if (preview_ && watched == preview_->viewport() && event->type() == QEvent::Resize && rendered_) {
        const auto width = rendered_->property("layoutWidth").toInt();
        if (width > 0 && width != preview_->viewport()->width()) {
            scheduleRefresh();
        }
    } else if (watched == preview_ && event->type() == QEvent::Show) {
        releaseTimer_->stop();
        if (!rendered_ || renderedRevision_ != editor_->textRevision()) {
            previewStale_ = true;
        }
        if (previewStale_) {
            QTimer::singleShot(0, this, &MarkdownPane::refreshPreview);
        }
    } else if (watched == preview_ && event->type() == QEvent::Hide) {
        refreshTimer_->stop();
        releaseTimer_->start(rendered_ && rendered_->property("layoutWidth").isValid() ? 0 : kPreviewIdleMs);
        if (cancel_) {
            cancel_->store(true);
            previewStale_ = true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

QWidget* MarkdownPane::pageFor(CodeEditor* editor) {
    for (QWidget* widget = editor; widget != nullptr; widget = widget->parentWidget()) {
        if (auto* pane = qobject_cast<MarkdownPane*>(widget)) {
            return pane;
        }
    }
    return editor;
}

CodeEditor* MarkdownPane::editorIn(QWidget* page) {
    if (auto* pane = qobject_cast<MarkdownPane*>(page)) {
        return pane->editor();
    }
    return qobject_cast<CodeEditor*>(page);
}

}  // namespace je
