#include "ui/HttpClientPanel.h"

#include "ui/ItemViewKeys.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

// 清單和回應的寬度比例 / The width ratio of the list and the response.
constexpr int kListStretch = 1;
constexpr int kViewStretch = 3;
constexpr int kUrlChars = 80;

QToolButton* textButton(const QString& text, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setAutoRaise(true);
    return button;
}

}  // namespace

HttpClientPanel::HttpClientPanel(QWidget* parent)
    : QWidget(parent), list_(new QListWidget(this)), summary_(new QLabel(this)), running_(new QLabel(this)),
      views_(new QStackedWidget(this)), text_(new QPlainTextEdit(this)), imageArea_(new QScrollArea(this)),
      image_(new QLabel(this)), cancel_(textButton(tr("Cancel"), this)), open_(textButton(tr("Open Response in Editor"), this)) {
    setObjectName(QStringLiteral("httpClientPanel"));
    auto* toolbar = new QHBoxLayout;
    toolbar->setContentsMargins(toolBarMargins());
    toolbar->setSpacing(toolBarSpacing());
    toolbar->addWidget(cancel_);
    toolbar->addWidget(open_);
    toolbar->addWidget(running_, 1);
    cancel_->setEnabled(false);
    open_->setEnabled(false);
    summary_->setTextFormat(Qt::PlainText);
    summary_->setContentsMargins(toolBarMargins());
    text_->setReadOnly(true);
    text_->setLineWrapMode(QPlainTextEdit::NoWrap);
    text_->setFont(editorFont());
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, text_, [this] { text_->setFont(editorFont()); });
    image_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    imageArea_->setWidget(image_);
    views_->addWidget(text_);
    views_->addWidget(imageArea_);
    auto* right = new QWidget(this);
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins({});
    rightLayout->addWidget(summary_);
    rightLayout->addWidget(views_, 1);
    auto* splitter = new QSplitter(this);
    splitter->addWidget(list_);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, kListStretch);
    splitter->setStretchFactor(1, kViewStretch);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->addLayout(toolbar);
    layout->addWidget(splitter, 1);
    activateOnReturn(list_);
    connect(list_, &QListWidget::currentRowChanged, this, &HttpClientPanel::selectionChanged);
    connect(cancel_, &QToolButton::clicked, this, &HttpClientPanel::cancelRequested);
    connect(open_, &QToolButton::clicked, this, [this] {
        const int row = list_->currentRow();
        if (row >= 0 && row < entries_.size() && !entries_.at(row).bodyFile.isEmpty()) {
            emit openRequested(entries_.at(row).bodyFile);
        }
    });
    connect(list_, &QListWidget::itemActivated, open_, &QToolButton::click);
}

void HttpClientPanel::setEntries(const QList<HttpHistoryEntry>& entries) {
    entries_ = entries;
    const QSignalBlocker blocker(list_);
    list_->clear();
    for (const HttpHistoryEntry& entry : entries_) {
        auto* item = new QListWidgetItem(itemText(entry), list_);
        item->setToolTip(entry.title);
    }
    text_->clear();
    summary_->clear();
    open_->setEnabled(false);
    if (!entries_.isEmpty()) {
        list_->setCurrentRow(0);
        selectionChanged();
    }
}

void HttpClientPanel::prependEntry(const HttpHistoryEntry& entry, const QString& text, const QImage& image) {
    // 紀錄讀得晚時可能已經含有這一筆 / A late history read may already hold this entry.
    if (!entries_.isEmpty() && entries_.first().time == entry.time && entries_.first().title == entry.title) {
        list_->setCurrentRow(0);
        showEntry(entries_.first(), text, image);
        return;
    }
    entries_.prepend(entry);
    while (entries_.size() > kHttpHistoryLimit) {
        entries_.removeLast();
        delete list_->takeItem(list_->count() - 1);
    }
    const QSignalBlocker blocker(list_);
    auto* item = new QListWidgetItem(itemText(entry));
    item->setToolTip(entry.title);
    list_->insertItem(0, item);
    list_->setCurrentRow(0);
    showEntry(entry, text, image);
}

void HttpClientPanel::showEntry(const HttpHistoryEntry& entry, const QString& text, const QImage& image) {
    if (!isSelected(entry)) {
        return;
    }
    updateSummary(entry);
    open_->setEnabled(!entry.bodyFile.isEmpty());
    if (image.isNull()) {
        text_->setPlainText(text);
        views_->setCurrentWidget(text_);
        return;
    }
    image_->setPixmap(QPixmap::fromImage(image));
    image_->adjustSize();
    views_->setCurrentWidget(imageArea_);
}

void HttpClientPanel::setRunning(const QString& text) {
    running_->setText(text);
    cancel_->setEnabled(!text.isEmpty());
}

void HttpClientPanel::selectionChanged() {
    const int row = list_->currentRow();
    if (row < 0 || row >= entries_.size()) {
        open_->setEnabled(false);
        return;
    }
    const HttpHistoryEntry& entry = entries_.at(row);
    updateSummary(entry);
    text_->setPlainText(tr("Loading…"));
    views_->setCurrentWidget(text_);
    emit entrySelected(entry);
}

void HttpClientPanel::updateSummary(const HttpHistoryEntry& entry) {
    const QLocale locale;
    QStringList parts{entry.statusLine.isEmpty() ? tr("No response") : entry.statusLine};
    parts.append(tr("%1 ms").arg(entry.durationMs));
    if (entry.size > 0) {
        parts.append(locale.formattedDataSize(entry.size));
    }
    parts.append(locale.toString(entry.time.toLocalTime(), QLocale::ShortFormat));
    summary_->setText(parts.join(QStringLiteral(" · ")));
}

QString HttpClientPanel::itemText(const HttpHistoryEntry& entry) const {
    const QString status = entry.status > 0 ? QString::number(entry.status) : QStringLiteral("—");
    QString url = entry.url;
    if (url.size() > kUrlChars) {
        url = url.left(kUrlChars) + u'…';
    }
    return QStringLiteral("%1  %2  %3 %4").arg(entry.time.toLocalTime().toString(QStringLiteral("HH:mm:ss")), status, entry.method, url);
}

bool HttpClientPanel::isSelected(const HttpHistoryEntry& entry) const {
    const int row = list_->currentRow();
    if (row < 0 || row >= entries_.size()) {
        return false;
    }
    const HttpHistoryEntry& current = entries_.at(row);
    return current.time == entry.time && current.bodyFile == entry.bodyFile && current.title == entry.title;
}

}  // namespace je
