#include "ui/MarkdownPane.h"

#include "core/Settings.h"
#include "ui/CodeEditor.h"

#include <QButtonGroup>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QScrollBar>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kRefreshDelayMs = 300;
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
    connect(editor_->document(), &QTextDocument::contentsChanged, this, &MarkdownPane::scheduleRefresh);
    connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, &MarkdownPane::syncScroll);
    connect(editor_, &CodeEditor::largeFileModeEntered, this, [this] {
        refreshTimer_->stop();
        layout_ = ViewLayout::EditorOnly;
        if (preview_) {
            preview_->hide();
            preview_->clear();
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
            refreshPreview();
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
    preview_->installEventFilter(this);
    splitter_->addWidget(preview_);
    splitter_->setSizes({splitter_->width() / 2, splitter_->width() / 2});
}

void MarkdownPane::scheduleRefresh() {
    previewStale_ = true;
    if (preview_ != nullptr && preview_->isVisible()) {
        refreshTimer_->start();
    }
}

void MarkdownPane::refreshPreview() {
    if (editor_->isLargeFile() || preview_ == nullptr || !preview_->isVisible() || !previewStale_) {
        return;
    }
    previewStale_ = false;
    QScrollBar* bar = preview_->verticalScrollBar();
    const int scroll = bar->value();
    // 相對路徑的圖片與連結以檔案所在資料夾為準 / Relative images and links resolve against the file's folder.
    const QString folder = QFileInfo(editor_->filePath()).absolutePath();
    preview_->document()->setBaseUrl(QUrl::fromLocalFile(folder + u'/'));
    preview_->setSearchPaths({folder});
    preview_->setMarkdown(editor_->currentText());
    bar->setValue(scroll);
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
    const QUrl resolved = preview_->document()->baseUrl().resolved(url);
    if (resolved.isLocalFile() && QFileInfo(resolved.toLocalFile()).isFile()) {
        emit fileLinkActivated(resolved.toLocalFile());
        return;
    }
    QDesktopServices::openUrl(resolved);
}

bool MarkdownPane::eventFilter(QObject* watched, QEvent* event) {
    if (watched == preview_ && event->type() == QEvent::Show && previewStale_) {
        QTimer::singleShot(0, this, &MarkdownPane::refreshPreview);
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
